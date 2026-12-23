// SPDX-License-Identifier: GPL-2.0
/* Bounded CRTC0 software trace. No MMIO, CMDQ waits, or per-frame printk. */
#include <drm/drm_framebuffer.h>
#include <linux/atomic.h>
#include <linux/cred.h>
#include <linux/debugfs.h>
#include <linux/ktime.h>
#include <linux/proc_fs.h>
#include <linux/sched.h>
#include <linux/seq_file.h>
#include <linux/spinlock.h>
#include <linux/vmalloc.h>

#include "mtk_drm_crtc.h"
#include "mtk_drm_ddp_comp.h"
#include "mtk_drm_drv.h"
#include "mtk_r80_frame.h"

#define R80_FRAMES 128
#define R80_BANKS 8
#define R80_PLANES 16
#define R80_PENDING 4

struct r80_bank {
	u32 comp;
	u32 phy_seen, phy_on, ext_seen, ext_on;
};

struct r80_plane {
	u64 mod, pending_mod;
	u32 plane, fb, idx, bank, slot, ext, zpos;
	u32 fmt, pending_fmt, pitch[DRM_FORMAT_MAX_PLANES], pending_pitch;
	u32 src[4], pending_src[2], pending_wh[2], compress, con;
	s32 dst[4];
	bool enable, legacy, const_blend, rejected, secure;
};

struct r80_frame {
	u64 seq, begin_ns, end_ns, wake, enable, timeout, underflow, hwc, fence, sf_fence;
	u32 plane_mask, crtc_id, width, height;
	u32 nr_banks, nr_planes, overflow;
	bool submitted;
	struct r80_bank bank[R80_BANKS];
	struct r80_plane plane[R80_PLANES];
};

struct r80_pending {
	const struct cmdq_pkt *pkt;
	struct task_struct *owner;
	struct r80_frame frame;
};

static DEFINE_SPINLOCK(r80_lock);
static struct r80_pending r80_pending[R80_PENDING];
static struct r80_frame r80_history[R80_FRAMES];
static u64 r80_seq, r80_completed;
static atomic64_t r80_lost = ATOMIC64_INIT(0);
static atomic64_t r80_wakes = ATOMIC64_INIT(0);
static atomic64_t r80_enables = ATOMIC64_INIT(0);
static atomic64_t r80_timeouts = ATOMIC64_INIT(0);
static atomic64_t r80_underflows = ATOMIC64_INIT(0);
static atomic64_t r80_last_wake = ATOMIC64_INIT(0);
static atomic64_t r80_last_enable = ATOMIC64_INIT(0);
static atomic64_t r80_last_timeout = ATOMIC64_INIT(0);
static atomic64_t r80_last_underflow = ATOMIC64_INIT(0);
static atomic_t r80_last_underflow_comp = ATOMIC_INIT(-1);
static struct dentry *r80_debug;
static struct proc_dir_entry *r80_proc;

static bool r80_target(struct drm_crtc *crtc)
{
	struct mtk_drm_private *priv;

	if (!crtc || drm_crtc_index(crtc) || !crtc->dev)
		return false;
	priv = crtc->dev->dev_private;
	return priv && priv->data && priv->data->mmsys_id == MMSYS_MT6885;
}

/* Pointer values are transient comparison keys and are never exported. */
static struct r80_pending *r80_find(const struct cmdq_pkt *pkt)
{
	unsigned int i;

	for (i = 0; i < R80_PENDING; i++)
		if (r80_pending[i].pkt == pkt && r80_pending[i].owner == current)
			return &r80_pending[i];
	return NULL;
}

void r80_frame_begin(struct drm_crtc *crtc, struct cmdq_pkt *pkt)
{
	struct mtk_crtc_state *s;
	struct r80_pending *p = NULL;
	unsigned long flags;
	unsigned int i;

	if (!pkt || !r80_target(crtc))
		return;
	s = to_mtk_crtc_state(crtc->state);
	spin_lock_irqsave(&r80_lock, flags);
	for (i = 0; i < R80_PENDING; i++) {
		struct r80_pending *candidate = &r80_pending[i];

		if (!candidate->pkt) {
			p = candidate;
			break;
		}
		/* Guard against a missing end, and do not emit a stale packet. */
		if (!p || candidate->frame.seq < p->frame.seq)
			p = candidate;
	}
	if (p->pkt)
		atomic64_inc(&r80_lost);
	p->pkt = pkt;
	p->owner = current;
	memset(&p->frame, 0, sizeof(p->frame));
	p->frame.seq = ++r80_seq;
	p->frame.begin_ns = ktime_get_boottime_ns();
	p->frame.hwc = s->prop_val[CRTC_PROP_OVL_DSI_SEQ];
	p->frame.fence = s->prop_val[CRTC_PROP_PRES_FENCE_IDX];
	p->frame.sf_fence = s->prop_val[CRTC_PROP_SF_PRES_FENCE_IDX];
	p->frame.plane_mask = s->base.plane_mask;
	p->frame.width = s->base.adjusted_mode.hdisplay;
	p->frame.height = s->base.adjusted_mode.vdisplay;
	p->frame.crtc_id = crtc->base.id;
	spin_unlock_irqrestore(&r80_lock, flags);
}

void r80_frame_end(struct drm_crtc *crtc, struct cmdq_pkt *pkt, bool submitted)
{
	struct r80_pending *p;
	unsigned long flags;

	if (!pkt || !r80_target(crtc))
		return;
	spin_lock_irqsave(&r80_lock, flags);
	p = r80_find(pkt);
	if (p) {
		p->frame.end_ns = ktime_get_boottime_ns();
		p->frame.submitted = submitted;
		p->frame.wake = atomic64_read(&r80_wakes);
		p->frame.enable = atomic64_read(&r80_enables);
		p->frame.timeout = atomic64_read(&r80_timeouts);
		p->frame.underflow = atomic64_read(&r80_underflows);
		r80_history[r80_completed++ % R80_FRAMES] = p->frame;
		p->pkt = NULL;
		p->owner = NULL;
	}
	spin_unlock_irqrestore(&r80_lock, flags);
}

void r80_ovl_mask(struct mtk_ddp_comp *comp, struct cmdq_pkt *pkt,
		  unsigned int slot, unsigned int ext, bool enable, bool all)
{
	struct r80_pending *p;
	struct r80_bank *b = NULL;
	unsigned long flags;
	unsigned int i;
	u32 mask;

	if (!pkt || !comp->mtk_crtc || !r80_target(&comp->mtk_crtc->base))
		return;
	spin_lock_irqsave(&r80_lock, flags);
	p = r80_find(pkt);
	if (!p)
		goto out;
	for (i = 0; i < p->frame.nr_banks; i++)
		if (p->frame.bank[i].comp == comp->id) {
			b = &p->frame.bank[i];
			break;
		}
	if (!b && p->frame.nr_banks < R80_BANKS) {
		b = &p->frame.bank[p->frame.nr_banks++];
		b->comp = comp->id;
	}
	if (!b || ext > 32 || slot > 31) {
		p->frame.overflow++;
		goto out;
	}
	if (all) {
		b->phy_seen = GENMASK(OVL_PHY_LAYER_NR - 1, 0);
		b->phy_on = enable ? BIT(0) : 0;
		b->ext_seen = GENMASK(2, 0);
		b->ext_on = 0;
	} else if (ext) {
		mask = BIT(ext - 1);
		b->ext_seen |= mask;
		b->ext_on = (b->ext_on & ~mask) | (enable ? mask : 0);
	} else {
		mask = BIT(slot);
		b->phy_seen |= mask;
		b->phy_on = (b->phy_on & ~mask) | (enable ? mask : 0);
	}
out:
	spin_unlock_irqrestore(&r80_lock, flags);
}

void r80_ovl_plane(struct mtk_ddp_comp *comp, struct cmdq_pkt *pkt,
		   const struct mtk_plane_state *s, unsigned int idx,
		   u32 con, bool const_blend, bool legacy_alpha, bool rejected)
{
	const struct drm_framebuffer *fb = s->base.fb;
	const struct mtk_plane_pending_state *l = &s->pending;
	struct r80_pending *p;
	struct r80_plane *d;
	unsigned long flags;

	if (!pkt || !comp->mtk_crtc || !r80_target(&comp->mtk_crtc->base))
		return;
	spin_lock_irqsave(&r80_lock, flags);
	p = r80_find(pkt);
	if (!p)
		goto out;
	if (p->frame.nr_planes == R80_PLANES) {
		p->frame.overflow++;
		goto out;
	}
	d = &p->frame.plane[p->frame.nr_planes++];
	d->plane = s->base.plane ? s->base.plane->base.id : 0;
	d->idx = idx;
	d->bank = comp->id;
	d->slot = s->comp_state.comp_id ? s->comp_state.lye_id : idx;
	d->ext = s->comp_state.comp_id ? s->comp_state.ext_lye_id : 0;
	d->zpos = s->base.zpos;
	d->enable = l->enable;
	d->rejected = rejected;
	d->secure = l->is_sec;
	if (d->secure)
		goto out;
	d->fb = fb ? fb->base.id : 0;
	d->fmt = fb ? fb->format->format : 0;
	d->mod = fb ? fb->modifier : 0;
	if (fb)
		memcpy(d->pitch, fb->pitches, sizeof(d->pitch));
	d->pending_fmt = l->format;
	d->pending_mod = l->modifier;
	d->pending_pitch = l->pitch;
	d->src[0] = s->base.src_x;
	d->src[1] = s->base.src_y;
	d->src[2] = s->base.src_w;
	d->src[3] = s->base.src_h;
	d->dst[0] = s->base.crtc_x;
	d->dst[1] = s->base.crtc_y;
	d->dst[2] = s->base.crtc_w;
	d->dst[3] = s->base.crtc_h;
	d->pending_src[0] = l->src_x;
	d->pending_src[1] = l->src_y;
	d->pending_wh[0] = l->width;
	d->pending_wh[1] = l->height;
	d->compress = l->prop_val[PLANE_PROP_COMPRESS];
	d->con = con;
	d->const_blend = const_blend;
	d->legacy = legacy_alpha;
out:
	spin_unlock_irqrestore(&r80_lock, flags);
}

void r80_idle_wake(struct drm_crtc *crtc)
{
	if (r80_target(crtc)) {
		atomic64_inc(&r80_wakes);
		atomic64_set(&r80_last_wake, ktime_get_boottime_ns());
	}
}

void r80_cmdq_timeout(struct drm_crtc *crtc)
{
	if (r80_target(crtc)) {
		atomic64_inc(&r80_timeouts);
		atomic64_set(&r80_last_timeout, ktime_get_boottime_ns());
	}
}

void r80_crtc_enable(struct drm_crtc *crtc)
{
	if (r80_target(crtc)) {
		atomic64_inc(&r80_enables);
		atomic64_set(&r80_last_enable, ktime_get_boottime_ns());
	}
}

void r80_ovl_underflow(struct mtk_ddp_comp *comp)
{
	struct mtk_drm_crtc *crtc = READ_ONCE(comp->mtk_crtc);

	if (crtc && r80_target(&crtc->base)) {
		atomic64_inc(&r80_underflows);
		atomic_set(&r80_last_underflow_comp, comp->id);
		atomic64_set(&r80_last_underflow, ktime_get_boottime_ns());
	}
}

struct r80_snapshot {
	u64 seq, completed, lost, wake, enable, timeout, underflow, now;
	u64 last_wake, last_enable, last_timeout, last_underflow;
	int last_underflow_comp;
	struct r80_frame frame[R80_FRAMES];
};

static int r80_show(struct seq_file *m, void *unused)
{
	struct r80_snapshot *s = m->private;
	u64 i, first = s->completed > R80_FRAMES ? s->completed - R80_FRAMES : 0;
	unsigned int j;

	seq_printf(m, "R-DRM80 v1 capture_ns=%llu begun=%llu ended=%llu evicted=%llu idle_exits=%llu enables=%llu cmdq_timeouts=%llu ovl_underflows=%llu last_idle_exit_ns=%llu last_enable_ns=%llu last_timeout_ns=%llu last_underflow_ns=%llu last_underflow_comp=%d\n",
		   s->now, s->seq, s->completed, s->lost, s->wake, s->enable, s->timeout,
		   s->underflow, s->last_wake, s->last_enable, s->last_timeout,
		   s->last_underflow, s->last_underflow_comp);
	for (i = first; i < s->completed; i++) {
		const struct r80_frame *f = &s->frame[i % R80_FRAMES];

		if (!f->seq) {
			seq_printf(m, "F lost_snapshot_slot=%llu\n", i);
			continue;
		}
		seq_printf(m, "F seq=%llu begin_ns=%llu end_ns=%llu hwc=%llu fence=%llu sf_fence=%llu crtc=%u mode=%ux%u drm_plane_mask=%#x submit_ok=%u idle_exits=%llu enables=%llu cmdq_timeouts=%llu ovl_underflows=%llu overflow=%u\n",
			   f->seq, f->begin_ns, f->end_ns, f->hwc, f->fence, f->sf_fence,
			   f->crtc_id, f->width, f->height, f->plane_mask, f->submitted,
			   f->wake, f->enable, f->timeout, f->underflow, f->overflow);
		for (j = 0; j < f->nr_banks; j++) {
			const struct r80_bank *b = &f->bank[j];

			seq_printf(m, " B comp=%u phy_seen=%#x phy_on=%#x ext_seen=%#x ext_on=%#x\n",
				   b->comp, b->phy_seen, b->phy_on, b->ext_seen, b->ext_on);
		}
		for (j = 0; j < f->nr_planes; j++) {
			const struct r80_plane *d = &f->plane[j];

			seq_printf(m, " P comp=%u idx=%u slot=%u/%u plane=%u z=%u enable=%u reject=%u secure=%u",
				   d->bank, d->idx, d->slot, d->ext, d->plane, d->zpos,
				   d->enable, d->rejected, d->secure);
			if (!d->secure)
				seq_printf(m, " fb=%u fmt=%#x mod=%#llx pitch=%u/%u/%u/%u fmt_arg=%#x mod_arg=%#llx pitch_arg=%u src16=%u,%u,%u,%u dst=%d,%d,%d,%d crop_arg=%u,%u,%u,%u compress=%u con=%#x const=%u legacy=%u",
					   d->fb, d->fmt, d->mod, d->pitch[0], d->pitch[1],
					   d->pitch[2], d->pitch[3], d->pending_fmt, d->pending_mod,
					   d->pending_pitch, d->src[0], d->src[1], d->src[2], d->src[3],
					   d->dst[0], d->dst[1], d->dst[2], d->dst[3], d->pending_src[0],
					   d->pending_src[1], d->pending_wh[0], d->pending_wh[1],
					   d->compress, d->con, d->const_blend, d->legacy);
			seq_putc(m, '\n');
		}
	}
	return 0;
}

static int r80_open(struct inode *inode, struct file *file)
{
	struct r80_snapshot *s;
	unsigned long flags;
	unsigned int i;
	u64 end;
	int ret;

	if (!uid_eq(current_euid(), GLOBAL_ROOT_UID))
		return -EACCES;
	/* Open is the on-demand timestamp/freeze point for this reader. */
	s = vzalloc(sizeof(*s));
	if (!s)
		return -ENOMEM;
	spin_lock_irqsave(&r80_lock, flags);
	end = s->completed = r80_completed;
	s->seq = r80_seq;
	s->now = ktime_get_boottime_ns();
	s->lost = atomic64_read(&r80_lost);
	s->wake = atomic64_read(&r80_wakes);
	s->enable = atomic64_read(&r80_enables);
	s->timeout = atomic64_read(&r80_timeouts);
	s->underflow = atomic64_read(&r80_underflows);
	s->last_wake = atomic64_read(&r80_last_wake);
	s->last_enable = atomic64_read(&r80_last_enable);
	s->last_timeout = atomic64_read(&r80_last_timeout);
	s->last_underflow = atomic64_read(&r80_last_underflow);
	s->last_underflow_comp = atomic_read(&r80_last_underflow_comp);
	spin_unlock_irqrestore(&r80_lock, flags);
	/* Copy at most one frame per critical section. Drop a slot if it wrapped. */
	for (i = 0; i < min_t(u64, end, R80_FRAMES); i++) {
		u64 pos = end - i - 1;

		spin_lock_irqsave(&r80_lock, flags);
		if (r80_completed - pos <= R80_FRAMES)
			s->frame[pos % R80_FRAMES] = r80_history[pos % R80_FRAMES];
		spin_unlock_irqrestore(&r80_lock, flags);
	}
	ret = single_open(file, r80_show, s);
	if (ret)
		vfree(s);
	return ret;
}

static int r80_release(struct inode *inode, struct file *file)
{
	struct seq_file *m = file->private_data;

	vfree(m->private);
	return single_release(inode, file);
}

static const struct file_operations r80_fops = {
	.owner = THIS_MODULE,
	.open = r80_open,
	.read = seq_read,
	.llseek = seq_lseek,
	.release = r80_release,
};

static const struct proc_ops r80_proc_ops = {
	.proc_open = r80_open,
	.proc_read = seq_read,
	.proc_lseek = seq_lseek,
	.proc_release = r80_release,
};

void r80_debug_init(void)
{
	r80_debug = debugfs_create_file("mtk_drm_r80_frames", 0400, NULL, NULL, &r80_fops);
	r80_proc = proc_create("mtk_drm_r80_frames", 0400, NULL, &r80_proc_ops);
}

void r80_debug_exit(void)
{
	proc_remove(r80_proc);
	debugfs_remove(r80_debug);
	r80_proc = NULL;
	r80_debug = NULL;
}
