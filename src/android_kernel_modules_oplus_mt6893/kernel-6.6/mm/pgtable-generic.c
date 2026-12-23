// SPDX-License-Identifier: GPL-2.0
/*
 *  mm/pgtable-generic.c
 *
 *  Generic pgtable methods declared in linux/pgtable.h
 *
 *  Copyright (C) 2010  Linus Torvalds
 */

#include <linux/pagemap.h>
#include <linux/hugetlb.h>
#include <linux/pgtable.h>
#include <linux/swap.h>
#include <linux/swapops.h>
#include <linux/mm_inline.h>
#include <asm/pgalloc.h>
#include <asm/tlb.h>
#include <linux/sched.h>
#include <linux/sched/debug.h>
#include <linux/sched/signal.h>
#include <linux/pid.h>
#include <linux/jiffies.h>
#include <linux/timekeeping.h>
#include <linux/atomic.h>
#include <linux/stacktrace.h>

/* ---- R-PTL: pte-lock owner tracking (RDUMP instrumentation) ---- */
struct r_ptl_rec {
	void *lock;
	int pid;
	char comm[16];
	unsigned long stamp;
	struct task_struct *task;
};
struct r_ptl_rec r_ptl_wait[NR_CPUS];
struct r_ptl_rec r_ptl_hold[NR_CPUS];

/* R-PTESEQ: pte progress counter (incremented on every pte lock acquire/wait record) */
unsigned long r_pte_seq;
EXPORT_SYMBOL_GPL(r_pte_seq);

/* R-HANGFLAG: set on R-SPIN/R-SPIN2 >2s spin; boottimer stops feeding HW WDT when set */
int r_hang_flag;
EXPORT_SYMBOL_GPL(r_hang_flag);

static void r_ptl_set(struct r_ptl_rec *r, void *lock)
{
	r_pte_seq++; /* R-PTESEQ */
	r->lock = lock;
	r->pid = current->pid;
	memcpy(r->comm, current->comm, sizeof(r->comm));
	r->stamp = jiffies;
	r->task = current;
}

/* R-PTEHOLD: clear this CPU's pte-hold record on unlock (called from pte unlock sites) */
void r_ptl_hold_clr(void)
{
	int c = raw_smp_processor_id();

	if (c < NR_CPUS && r_ptl_hold[c].lock) {
		r_ptl_hold[c].lock = NULL;
		r_ptl_hold[c].stamp = 0;
	}
}

/* R-EVT: record last synchronize_rcu_expedited() / lru_cache_disable() call */
struct r_evt_rec {
	unsigned long stamp;
	unsigned long ret;
	int cpu;
	int pid;
	char comm[16];
	unsigned long frames[8]; /* R-EVT-STACK */
	unsigned int nframes;
};
struct r_evt_rec r_evt_exp, r_evt_lru;

/* R-LRUACQ: broad lru_lock acquisition record (folio_lruvec_lock* in mm/memcontrol.c) */
struct r_lru_acq_rec {
	unsigned long stamp;
	void *lock;
	int pid;
	char comm[16];
};
struct r_lru_acq_rec r_lru_acq[NR_CPUS];

/* R-2EZ: lru_acq history ring (8) + hold duration + last clear */
struct r_lru_hist_rec {
	unsigned long stamp;
	void *lock;
	int pid;
	char comm[16];
};
struct r_lru_hist_rec r_lru_hist[NR_CPUS][8];
int r_lru_hist_idx[NR_CPUS];
unsigned long r_lru_hold_start[NR_CPUS];
unsigned long r_lru_last_hold[NR_CPUS];
unsigned long r_lru_clr_stamp[NR_CPUS];
int r_lru_clr_pid[NR_CPUS];
char r_lru_clr_comm[NR_CPUS][16];

/* R-HRTBEAT: per-CPU heartbeat written by boottimer module's periodic all-CPU hrtimer (hardirq) */
unsigned long r_hrt_last[NR_CPUS];
int r_hrt_cnt[NR_CPUS];
EXPORT_SYMBOL_GPL(r_hrt_last);
EXPORT_SYMBOL_GPL(r_hrt_cnt);

/* R-IRQOFF: per-CPU last irq-disable call site (R-IRQOFF2: guard+pid+comm+preempt_count) */
unsigned long r_irqoff_last[NR_CPUS];
unsigned long r_irqoff_ret[NR_CPUS];
int r_irqoff_pid[NR_CPUS];
char r_irqoff_comm[NR_CPUS][16];
int r_irqoff_pc[NR_CPUS];
unsigned long r_irqoff_ret1[NR_CPUS]; /* R-PC2FO/R-IRQOFF1 */

void r_irqoff_rec(void)
{
	int c = raw_smp_processor_id();

	if (irqs_disabled())
		return; /* record only the outermost disable (entering from irqs-enabled state) */
	if (c < NR_CPUS) {
		r_irqoff_last[c] = jiffies;
		r_irqoff_ret[c] = (unsigned long)__builtin_return_address(0);
		r_irqoff_ret1[c] = (unsigned long)__builtin_return_address(1); /* R-IRQOFF1 */
		r_irqoff_pid[c] = current->pid;
		memcpy(r_irqoff_comm[c], current->comm, 16);
		r_irqoff_pc[c] = preempt_count();
	}
}
EXPORT_SYMBOL_GPL(r_irqoff_rec);

/* R-PC2FO: last percpu_counter_add_batch() call per CPU: fbc address + caller (+counter value) */
struct r_pc2fo_rec {
	unsigned long stamp;
	void *fbc;
	unsigned long ret;
	long long count;
};
struct r_pc2fo_rec r_pc2fo[NR_CPUS];

void r_pc_rec(void *fbc, unsigned long ret)
{
	int c = raw_smp_processor_id();

	if (c < NR_CPUS) {
		r_pc2fo[c].stamp = jiffies;
		r_pc2fo[c].fbc = fbc;
		r_pc2fo[c].ret = ret;
		r_pc2fo[c].count = fbc ? *(s64 *)((char *)fbc + 8) : 0;
	}
}
EXPORT_SYMBOL_GPL(r_pc_rec);

/* R-SLUBW: per-CPU last slub n->list_lock wait site (lock ptr + qspinlock word) */
struct r_slubw_rec {
	unsigned long stamp;
	void *lock;
	int pid;
	char comm[16];
};
struct r_slubw_rec r_slubw[NR_CPUS];

void r_slub_lock_rec(void *lock)
{
	int c = raw_smp_processor_id();

	if (c < NR_CPUS) {
		r_slubw[c].stamp = jiffies;
		r_slubw[c].lock = lock;
		r_slubw[c].pid = current->pid;
		memcpy(r_slubw[c].comm, current->comm, 16);
	}
}
EXPORT_SYMBOL_GPL(r_slub_lock_rec);

/* R-WAITW: per-CPU last completion wait lock spin site (x ptr, lock word, caller chain) */
struct r_waitw_rec {
	unsigned long stamp;
	void *x;
	void *lock;
	unsigned int val;
	int pid;
	char comm[16];
	unsigned long ra0;
	unsigned long ra1;
};
struct r_waitw_rec r_waitw[NR_CPUS];

void r_waitw_rec(void *x, void *lock, unsigned long ra0, unsigned long ra1)
{
	int c = raw_smp_processor_id();

	if (c < NR_CPUS) {
		r_waitw[c].stamp = jiffies;
		r_waitw[c].x = x;
		r_waitw[c].lock = lock;
		r_waitw[c].val = lock ? *(u32 *)lock : 0;
		r_waitw[c].pid = current->pid;
		memcpy(r_waitw[c].comm, current->comm, 16);
		r_waitw[c].ra0 = ra0;
		r_waitw[c].ra1 = ra1;
	}
}
EXPORT_SYMBOL_GPL(r_waitw_rec);

/* R-EXITK: per-CPU last el1_irq exit pstate (after preempt_schedule_irq, before exit_to_kernel_mode) */
struct r_exitk_rec {
	unsigned long stamp;
	unsigned long pstate;
	int pid;
	char comm[16];
};
struct r_exitk_rec r_exitk[NR_CPUS];

void r_exitk_rec(unsigned long pstate)
{
	int c = raw_smp_processor_id();

	if (c < NR_CPUS) {
		r_exitk[c].stamp = jiffies;
		r_exitk[c].pstate = pstate;
		r_exitk[c].pid = current->pid;
		memcpy(r_exitk[c].comm, current->comm, 16);
	}
}
EXPORT_SYMBOL_GPL(r_exitk_rec);

/* R-EXITK2: record after __exit_to_kernel_mode() (i.e. just before returning from exit_to_kernel_mode) */
struct r_exitk_rec r_exitk2[NR_CPUS];

void r_exitk2_rec(unsigned long pstate)
{
	int c = raw_smp_processor_id();

	if (c < NR_CPUS) {
		r_exitk2[c].stamp = jiffies;
		r_exitk2[c].pstate = pstate;
		r_exitk2[c].pid = current->pid;
		memcpy(r_exitk2[c].comm, current->comm, 16);
	}
}
EXPORT_SYMBOL_GPL(r_exitk2_rec);

/* R-SUPPREQ: ring of optee_supp_thrd_req entries (func/num_params) to see which RPC is pending */
struct r_supp_rec {
	unsigned long stamp;
	unsigned int func;
	unsigned long num;
	int pid;
	char comm[16];
};
struct r_supp_rec r_supp_hist[16];
int r_supp_idx;

void r_supp_rec(unsigned int func, unsigned long num)
{
	unsigned long flags;
	(void)flags;
	int i;

	i = r_supp_idx++ & 15;
	r_supp_hist[i].stamp = jiffies;
	r_supp_hist[i].func = func;
	r_supp_hist[i].num = num;
	r_supp_hist[i].pid = current->pid;
	memcpy(r_supp_hist[i].comm, current->comm, 16);
}
EXPORT_SYMBOL_GPL(r_supp_rec);

/* R-UFSREQ: ring of ufs_bsg_request() calls (msgcode/rpmb_type + pending flag) */
struct r_ufs_rec {
	unsigned long t_in;
	unsigned long t_out;
	unsigned int msgcode;
	unsigned int rpmb_type;
	int ret;
	int pid;
	char comm[16];
};
struct r_ufs_rec r_ufs_hist[16];
int r_ufs_idx;

int r_ufs_rec_in(unsigned int msgcode, unsigned int rpmb_type)
{
	unsigned long flags;
	(void)flags;
	int i;

	i = r_ufs_idx++ & 15;
	r_ufs_hist[i].t_in = jiffies;
	r_ufs_hist[i].t_out = 0;
	r_ufs_hist[i].msgcode = msgcode;
	r_ufs_hist[i].rpmb_type = rpmb_type;
	r_ufs_hist[i].ret = 0;
	r_ufs_hist[i].pid = current->pid;
	memcpy(r_ufs_hist[i].comm, current->comm, 16);
	return i;
}
EXPORT_SYMBOL_GPL(r_ufs_rec_in);

void r_ufs_rec_out(int idx, int ret)
{
	unsigned long flags;
	(void)flags;

	if (idx < 0 || idx >= 16)
		return;
	r_ufs_hist[idx].t_out = jiffies;
	r_ufs_hist[idx].ret = ret;
}
EXPORT_SYMBOL_GPL(r_ufs_rec_out);

/* R-RPMBREQ: ring of MTK rpmb ioctl requests (/dev/rpmb0: rpmb_ioctl_ufs) */
struct r_rpmb_rec {
	unsigned long t_in;
	unsigned long t_out;
	unsigned int cmd;
	int ret;
	int pid;
	char comm[16];
};
struct r_rpmb_rec r_rpmb_hist[16];
int r_rpmb_idx;

int r_rpmb_in(unsigned int cmd)
{
	unsigned long flags;
	(void)flags;
	int i;

	i = r_rpmb_idx++ & 15;
	r_rpmb_hist[i].t_in = jiffies;
	r_rpmb_hist[i].t_out = 0;
	r_rpmb_hist[i].cmd = cmd;
	r_rpmb_hist[i].ret = 0;
	r_rpmb_hist[i].pid = current->pid;
	memcpy(r_rpmb_hist[i].comm, current->comm, 16);
	return i;
}
EXPORT_SYMBOL_GPL(r_rpmb_in);

void r_rpmb_out(int idx, int ret)
{
	unsigned long flags;
	(void)flags;

	if (idx < 0 || idx >= 16)
		return;
	r_rpmb_hist[idx].t_out = jiffies;
	r_rpmb_hist[idx].ret = ret;
}
EXPORT_SYMBOL_GPL(r_rpmb_out);

/* R-SUPEVT: ring of optee supplicant protocol events (recv/thrd_req/send/fs cmd) */
struct r_supevt_rec {
	unsigned long stamp;
	int kind;
	unsigned long a, b, c, d;
	int pid;
	char comm[16];
};
struct r_supevt_rec r_supevt_hist[48];
int r_supevt_idx;

void r_supevt_rec(int kind, unsigned long a, unsigned long b, unsigned long c, unsigned long d)
{
	unsigned long flags;
	(void)flags;
	int i;

	i = r_supevt_idx++ % 48;
	if (i < 0) i = 0;
	r_supevt_hist[i].stamp = jiffies;
	r_supevt_hist[i].kind = kind;
	r_supevt_hist[i].a = a;
	r_supevt_hist[i].b = b;
	r_supevt_hist[i].c = c;
	r_supevt_hist[i].d = d;
	r_supevt_hist[i].pid = current->pid;
	memcpy(r_supevt_hist[i].comm, current->comm, 16);
}
EXPORT_SYMBOL_GPL(r_supevt_rec);

/* ============ disp-port 2t57: R-OE per-CPU ordered optee record battery ============
 * Preallocated per-CPU ring (no allocation at runtime, no printk on hot path,
 * no global lock).  r_oe_rec(): local_irq_save + per-CPU reservation; old ts is
 * invalidated first, new ts is published last with smp_store_release so the
 * dumper can validate (ts pre/post + seq) and skip in-progress slots.
 * Scalar-only payload: kind, monotonic request id, a/b/c scalars, pid, ts.
 */
#define R_OE_N 32
struct r_oe_rec {
	u64 ts;		/* ktime_get_mono_fast_ns(); 0 = invalid / being written */
	u64 id;		/* monotonic request identity (0 = none) */
	u32 seq;	/* per-CPU reservation index */
	u32 kind;	/* event kind (see work/optee_diag/2T57_BUILD.md) */
	u32 a, b, c;	/* scalar args only (no pointers / payloads) */
	int pid;	/* full pid_t */
};
static struct r_oe_rec r_oe_ring[NR_CPUS][R_OE_N];
static u32 r_oe_idx[NR_CPUS];

void r_oe_rec(u32 kind, u64 id, u32 a, u32 b, u32 c)
{
	int cpu;
	u32 idx, slot;
	struct r_oe_rec *r;
	u64 ts;

	/* Task-context-only recorder: all callers are optee syscall paths and one
	 * late_initcall; never called from IRQ/NMI.  preempt_disable_notrace keeps
	 * CPU pinned WITHOUT local_irq_save (which is instrumented by r_irqoff_rec
	 * and would overwrite the IRQ-off breadcrumbs). */
	preempt_disable_notrace();
	cpu = raw_smp_processor_id();
	if (cpu >= NR_CPUS) {
		preempt_enable_notrace();
		return;
	}
	idx = r_oe_idx[cpu];
	r_oe_idx[cpu] = idx + 1;
	slot = idx & (R_OE_N - 1);
	r = &r_oe_ring[cpu][slot];
	WRITE_ONCE(r->ts, 0);			/* invalidate old slot first */
	smp_wmb();
	WRITE_ONCE(r->seq, idx);
	WRITE_ONCE(r->kind, kind);
	WRITE_ONCE(r->id, id);
	WRITE_ONCE(r->a, a);
	WRITE_ONCE(r->b, b);
	WRITE_ONCE(r->c, c);
	WRITE_ONCE(r->pid, current->pid);
	ts = ktime_get_mono_fast_ns();
	smp_store_release(&r->ts, ts);		/* publish: ts last */
	preempt_enable_notrace();
}
EXPORT_SYMBOL_GPL(r_oe_rec);

void r_oe_dump(void)
{
	int cpu, k, cnt = 0;
	u64 now = ktime_get_mono_fast_ns();
	unsigned long now_j = jiffies;

	pr_emerg("R-OE: ==== per-CPU optee record battery (2t57) begin ====\n");
	for_each_online_cpu(cpu) {
		unsigned long hb = READ_ONCE(r_hrt_last[cpu]);
		int hc = READ_ONCE(r_hrt_cnt[cpu]);
		u32 ridx = READ_ONCE(r_oe_idx[cpu]);
		u32 rn = ridx > R_OE_N ? R_OE_N : ridx;
		u32 rwrap = ridx > R_OE_N ? ridx - R_OE_N : 0;

		pr_emerg("R-OE: HB cpu=%d age_ms=%ld cnt=%d recs=%u idx=%u wrap=%u\n",
			 cpu, hb ? (long)((now_j - hb) * 1000 / HZ) : -1L, hc,
			 rn, ridx, rwrap);
	}
	for_each_online_cpu(cpu) {
		u32 idx = READ_ONCE(r_oe_idx[cpu]);
		u32 start = idx > R_OE_N ? idx - R_OE_N : 0;

		for (k = (int)start; k < (int)idx; k++) {
			struct r_oe_rec *r = &r_oe_ring[cpu][k & (R_OE_N - 1)];
			u64 ts1 = smp_load_acquire(&r->ts);
			u32 seq = READ_ONCE(r->seq);
			u64 id, ts2;
			u32 kind, a, b, c;
			int pid;

			if (!ts1 || seq != (u32)k)
				continue;
			if (ts1 > now)		/* record newer than dump start */
				continue;
			id = READ_ONCE(r->id);
			kind = READ_ONCE(r->kind);
			a = READ_ONCE(r->a);
			b = READ_ONCE(r->b);
			c = READ_ONCE(r->c);
			pid = READ_ONCE(r->pid);
			smp_rmb();		/* order the field reads before re-checking ts */
			ts2 = smp_load_acquire(&r->ts);
			if (ts2 != ts1)		/* slot reused while reading */
				continue;
			pr_emerg("R-OE: c=%d s=%u k=%u id=%llu ts=%llu age_ms=%lld a=0x%x b=0x%x c=0x%x pid=%d\n",
				 cpu, seq, kind, (unsigned long long)id,
				 (unsigned long long)ts1,
				 (long long)((now - ts1) / 1000000LL),
				 a, b, c, pid);
			cnt++;
		}
	}
	pr_emerg("R-OE: dump end n=%d now_ns=%llu\n", cnt,
		 (unsigned long long)now);
}

static int __init r_oe_init(void)
{
	/* positive check: one INIT record (kind 0) + one boot line */
	r_oe_rec(0, 0, (u32)num_online_cpus(), R_OE_N, 0);
	pr_emerg("R-OE: battery ready (2t57) cpus=%u recs=%d\n",
		 num_online_cpus(), R_OE_N);
	return 0;
}
late_initcall(r_oe_init);

/* R-FSRPC: keep last FS-RPC (cmd=2) subcmd/path for dump (survives console ring overwrite) */
struct r_fsrpc_rec {
	unsigned long stamp;
	unsigned long sub;
	unsigned long sz;
	char path[64];
	int pid;
	char comm[16];
};
struct r_fsrpc_rec r_fsrpc_hist[8];
int r_fsrpc_idx;

void r_fsrpc_save(unsigned long sub, unsigned long sz, const char *path)
{
	int i = r_fsrpc_idx++ & 7;

	r_fsrpc_hist[i].stamp = jiffies;
	r_fsrpc_hist[i].sub = sub;
	r_fsrpc_hist[i].sz = sz;
	strscpy(r_fsrpc_hist[i].path, path ? path : "?", sizeof(r_fsrpc_hist[i].path));
	r_fsrpc_hist[i].pid = current->pid;
	memcpy(r_fsrpc_hist[i].comm, current->comm, 16);
}
EXPORT_SYMBOL_GPL(r_fsrpc_save);

static unsigned long r_snap_no;

/* R-IRQON: per-CPU last irq-enable / irq-restore (flags: DAIF value; 0 => arch_local_irq_enable) */
unsigned long r_irqon_last[NR_CPUS];
unsigned long r_irqon_ret[NR_CPUS];
unsigned long r_irqon_flags[NR_CPUS];

void r_irqon_rec(unsigned long flags)
{
	int c = raw_smp_processor_id();

	if (c < NR_CPUS) {
		r_irqon_last[c] = jiffies;
		r_irqon_ret[c] = (unsigned long)__builtin_return_address(0);
		r_irqon_flags[c] = flags;
	}
}
EXPORT_SYMBOL_GPL(r_irqon_rec);

void r_lru_acq_rec(void *lock)
{
	int c = raw_smp_processor_id();
	int hi;

	r_lru_acq[c].stamp = jiffies;
	r_lru_acq[c].lock = lock;
	r_lru_acq[c].pid = current->pid;
	memcpy(r_lru_acq[c].comm, current->comm, sizeof(r_lru_acq[c].comm));
	r_lru_hold_start[c] = jiffies; /* R-2EZ */
	hi = r_lru_hist_idx[c]++ & 7;
	r_lru_hist[c][hi].stamp = jiffies;
	r_lru_hist[c][hi].lock = lock;
	r_lru_hist[c][hi].pid = current->pid;
	memcpy(r_lru_hist[c][hi].comm, current->comm, 16);
}

void r_lru_acq_clr(void)
{
	int c = raw_smp_processor_id();

	/* R-2EZ: hold duration + last clear info */
	if (r_lru_hold_start[c])
		r_lru_last_hold[c] = jiffies - r_lru_hold_start[c];
	r_lru_hold_start[c] = 0;
	r_lru_clr_stamp[c] = jiffies;
	r_lru_clr_pid[c] = current->pid;
	memcpy(r_lru_clr_comm[c], current->comm, 16);
	r_lru_acq[c].stamp = 0;
}

/* R-EVT2: lru_lock holder tracking (set in folio_batch_move_lru after lock, clear after unlock) */
struct r_lru_hold_rec {
	unsigned long stamp;
	int cpu;
	int pid;
	char comm[16];
};
struct r_lru_hold_rec r_lru_hold[NR_CPUS];

void r_lru_hold_set(void)
{
	int c = raw_smp_processor_id();

	r_lru_hold[c].stamp = jiffies;
	r_lru_hold[c].cpu = c;
	r_lru_hold[c].pid = current->pid;
	memcpy(r_lru_hold[c].comm, current->comm, sizeof(r_lru_hold[c].comm));
}

void r_lru_hold_clr(void)
{
	int c = raw_smp_processor_id();

	r_lru_hold[c].stamp = 0;
}

static void r_evt_set(struct r_evt_rec *r)
{
	r->stamp = jiffies;
	r->cpu = raw_smp_processor_id();
	r->pid = current->pid;
	memcpy(r->comm, current->comm, sizeof(r->comm));
}

void r_evt_exp_rec(unsigned long caller)
{
	r_evt_set(&r_evt_exp);
	r_evt_exp.ret = caller; /* R-LRUTEST: caller of synchronize_rcu_expedited */
	r_evt_exp.nframes = stack_trace_save(r_evt_exp.frames, 8, 1); /* R-EVT-STACK */
}

void r_evt_lru_rec(unsigned long caller)
{
	r_evt_set(&r_evt_lru);
	r_evt_lru.ret = caller; /* R-LRUTEST: caller of lru_cache_disable */
	r_evt_lru.nframes = stack_trace_save(r_evt_lru.frames, 8, 1); /* R-EVT-STACK */
}

static bool r_is_supp_comm(const char *c)
{
	return strstr(c, "supplicant") || strstr(c, "optee") || strstr(c, "tee_supp");
}

static bool r_is_dtask_comm(const char *c)
{
	return !strcmp(c, "init") || strstr(c, "ufs") || strstr(c, "btag") ||
	       strstr(c, "mitee") || strstr(c, "gatekeeper") || strstr(c, "mivr") ||
	       strstr(c, "mtk_drm_disp_idlemgr") || strstr(c, "cmdq_buffer_usage") ||
	       strstr(c, "supplicant") || strstr(c, "optee") || strstr(c, "tee_supp");
}

void r_ptl_dump(void)
{
	int i;
	int n = nr_cpu_ids > NR_CPUS ? NR_CPUS : nr_cpu_ids;

	unsigned long snap_j = jiffies;
	static struct r_ptl_rec s_wait[NR_CPUS], s_hold[NR_CPUS];
	static struct r_lru_acq_rec s_acq[NR_CPUS];
	int hi4;

	memcpy(s_wait, r_ptl_wait, sizeof(s_wait));
	memcpy(s_hold, r_ptl_hold, sizeof(s_hold));
	memcpy(s_acq, r_lru_acq, sizeof(s_acq));

	r_snap_no++;
	pr_emerg("R-PTL: ==== snapshot #%lu pte-lock table (jiffies=%lu nr_cpu=%d) ====\n", r_snap_no, jiffies, n);
	r_oe_dump();	/* 2t57: R-OE early (survives later dump blockage) */
	for (i = 0; i < n; i++) {
		if (s_wait[i].lock)
			pr_emerg("R-PTL: WAIT cpu=%d lock=%px val=0x%x pid=%d comm=%s age_j=%lu\n",
				 i, s_wait[i].lock, *(u32 *)s_wait[i].lock, s_wait[i].pid,
				 s_wait[i].comm, snap_j - s_wait[i].stamp);
	}
	for (i = 0; i < n; i++) {
		if (s_hold[i].lock)
			pr_emerg("R-PTL: HOLD cpu=%d lock=%px val=0x%x pid=%d comm=%s age_j=%lu\n",
				 i, s_hold[i].lock, *(u32 *)s_hold[i].lock, s_hold[i].pid,
				 s_hold[i].comm, snap_j - s_hold[i].stamp);
	}
	/* R-PTLH: heavy — holder stacks via sched_show_task for recent holders (<30s) */
	for (i = 0; i < n; i++) {
		if (s_hold[i].task && s_hold[i].lock && s_hold[i].stamp &&
		    (snap_j - s_hold[i].stamp) < 30 * HZ) {
			pr_emerg("R-PTL: holder stack cpu=%d pid=%d comm=%s age_j=%lu:\n",
				 i, s_hold[i].pid, s_hold[i].comm,
				 snap_j - s_hold[i].stamp);
			sched_show_task(s_hold[i].task);
		}
	}
	pr_emerg("R-PTL: EVT exp age_j=%lu cpu=%d pid=%d comm=%s caller=%pS\n",
		 r_evt_exp.stamp ? snap_j - r_evt_exp.stamp : 0UL, r_evt_exp.cpu,
		 r_evt_exp.pid, r_evt_exp.comm, (void *)r_evt_exp.ret);
	pr_emerg("R-PTL: EVT lru_disable age_j=%lu cpu=%d pid=%d comm=%s caller=%pS\n",
		 r_evt_lru.stamp ? snap_j - r_evt_lru.stamp : 0UL, r_evt_lru.cpu,
		 r_evt_lru.pid, r_evt_lru.comm, (void *)r_evt_lru.ret);
	{
		int fi;

		for (fi = 0; fi < (int)r_evt_exp.nframes && fi < 8; fi++)
			pr_emerg("R-PTL: EVT exp frame[%d] %pS\n", fi, (void *)r_evt_exp.frames[fi]);
		for (fi = 0; fi < (int)r_evt_lru.nframes && fi < 8; fi++)
			pr_emerg("R-PTL: EVT lru_disable frame[%d] %pS\n", fi, (void *)r_evt_lru.frames[fi]);
	}
	{
		extern atomic_t lru_disable_count;
		int hi;

		pr_emerg("R-PTL: EVT lru_count=%d\n", atomic_read(&lru_disable_count));
		for (hi = 0; hi < nr_cpu_ids && hi < NR_CPUS; hi++) {
			if (r_lru_hold[hi].stamp)
				pr_emerg("R-PTL: EVT lru_hold cpu=%d age_j=%lu pid=%d comm=%s\n",
					 hi, snap_j - r_lru_hold[hi].stamp, r_lru_hold[hi].pid,
					 r_lru_hold[hi].comm);
		}
		for (hi = 0; hi < nr_cpu_ids && hi < NR_CPUS; hi++) {
			if (s_acq[hi].stamp)
				pr_emerg("R-PTL: EVT lru_acq cpu=%d age_j=%lu pid=%d comm=%s lock=%px val=0x%x\n",
					 hi, snap_j - s_acq[hi].stamp,
					 s_acq[hi].pid, s_acq[hi].comm, s_acq[hi].lock,
					 s_acq[hi].lock ? *(u32 *)s_acq[hi].lock : 0);
		}

		/* R-LRUHOLD: decode lru_lock qspinlock word -> owner cpu (tail), map to holder rec */
		for (hi = 0; hi < nr_cpu_ids && hi < NR_CPUS; hi++) {
			u32 v;
			int oc;

			if (!s_acq[hi].stamp || !s_acq[hi].lock)
				continue;
			v = *(u32 *)s_acq[hi].lock;
			oc = (int)(((v >> 18) & 0x3fff) - 1);
			if (oc >= 0 && oc < NR_CPUS && s_acq[oc].stamp &&
			    s_acq[oc].lock == s_acq[hi].lock)
				pr_emerg("R-PTL: LRUHOLD cpu=%d age_j=%lu pid=%d comm=%s lock=%px val=0x%x owner_cpu=%d holder_pid=%d holder_comm=%s holder_age_j=%lu\n",
					 hi, snap_j - s_acq[hi].stamp, s_acq[hi].pid, s_acq[hi].comm,
					 s_acq[hi].lock, v, oc, s_acq[oc].pid, s_acq[oc].comm,
					 snap_j - s_acq[oc].stamp);
			else
				pr_emerg("R-PTL: LRUHOLD cpu=%d age_j=%lu pid=%d comm=%s lock=%px val=0x%x owner_cpu=%d holder_pid=-1 holder_comm=? holder_age_j=0\n",
					 hi, snap_j - s_acq[hi].stamp, s_acq[hi].pid, s_acq[hi].comm,
					 s_acq[hi].lock, v, oc);
		}

		for (hi4 = 0; hi4 < nr_cpu_ids && hi4 < NR_CPUS; hi4++) {
			int hk, cnt = r_lru_hist_idx[hi4];

			for (hk = 0; hk < 8 && hk < cnt; hk++) {
				int idx = (cnt - 1 - hk) & 7;

				pr_emerg("R-PTL: EVT lru_hist cpu=%d age_j=%lu pid=%d comm=%s lock=%px\n",
					 hi4, snap_j - r_lru_hist[hi4][idx].stamp,
					 r_lru_hist[hi4][idx].pid, r_lru_hist[hi4][idx].comm,
					 r_lru_hist[hi4][idx].lock);
				if (r_lru_hist[hi4][idx].lock) {
					u32 hv = *(u32 *)r_lru_hist[hi4][idx].lock;

					pr_emerg("R-PTL: LRUVAL cpu=%d age_j=%lu lock=%px val=0x%x owner_cpu=%d\n",
						 hi4, snap_j - r_lru_hist[hi4][idx].stamp,
						 r_lru_hist[hi4][idx].lock, hv,
						 (int)(((hv >> 18) & 0x3fff) - 1));
				}
			}
			if (r_lru_clr_stamp[hi4])
				pr_emerg("R-PTL: EVT lru_clr cpu=%d age_j=%lu pid=%d comm=%s last_hold_j=%lu\n",
					 hi4, snap_j - r_lru_clr_stamp[hi4], r_lru_clr_pid[hi4],
					 r_lru_clr_comm[hi4], r_lru_last_hold[hi4]);
			if (s_acq[hi4].stamp) {
				struct task_struct *lt = pid_task(find_vpid(s_acq[hi4].pid), PIDTYPE_PID);

				pr_emerg("R-PTL: lru_holder_stk cpu=%d pid=%d comm=%s\n",
					 hi4, s_acq[hi4].pid, s_acq[hi4].comm);
				if (lt)
					sched_show_task(lt);
			}
		}
	}
	{
		int hi3;

		{
			int fi;

			for (fi = 0; fi < 8; fi++)
				if (r_fsrpc_hist[fi].stamp)
					pr_emerg("R-PTL: FSRPC age_j=%lu sub=%lu sz=%lu path=%s pid=%d comm=%s\n",
						 snap_j - r_fsrpc_hist[fi].stamp, r_fsrpc_hist[fi].sub,
						 r_fsrpc_hist[fi].sz, r_fsrpc_hist[fi].path,
						 r_fsrpc_hist[fi].pid, r_fsrpc_hist[fi].comm);
		}
		{
			int ei;

			for (ei = 0; ei < 48; ei++)
				if (r_supevt_hist[ei].stamp)
					pr_emerg("R-PTL: SUPEVT age_j=%lu kind=%d a=0x%lx b=0x%lx c=0x%lx d=0x%lx pid=%d comm=%s\n",
						 snap_j - r_supevt_hist[ei].stamp,
						 r_supevt_hist[ei].kind, r_supevt_hist[ei].a,
						 r_supevt_hist[ei].b, r_supevt_hist[ei].c,
						 r_supevt_hist[ei].d, r_supevt_hist[ei].pid,
						 r_supevt_hist[ei].comm);
		}
		{
			int ri;

			for (ri = 0; ri < 16; ri++)
				if (r_rpmb_hist[ri].t_in)
					pr_emerg("R-PTL: RPMBREQ t_in_age_j=%lu dur_j=%lu cmd=%u ret=%d pending=%d pid=%d comm=%s\n",
						 snap_j - r_rpmb_hist[ri].t_in,
						 r_rpmb_hist[ri].t_out ? r_rpmb_hist[ri].t_out - r_rpmb_hist[ri].t_in : 0UL,
						 r_rpmb_hist[ri].cmd, r_rpmb_hist[ri].ret,
						 r_rpmb_hist[ri].t_out ? 0 : 1,
						 r_rpmb_hist[ri].pid, r_rpmb_hist[ri].comm);
		}
		{
			int ui;

			for (ui = 0; ui < 16; ui++)
				if (r_ufs_hist[ui].t_in)
					pr_emerg("R-PTL: UFSREQ t_in_age_j=%lu dur_j=%lu msgcode=0x%x rpmb_type=%u ret=%d pending=%d pid=%d comm=%s\n",
						 snap_j - r_ufs_hist[ui].t_in,
						 r_ufs_hist[ui].t_out ? r_ufs_hist[ui].t_out - r_ufs_hist[ui].t_in : 0UL,
						 r_ufs_hist[ui].msgcode, r_ufs_hist[ui].rpmb_type,
						 r_ufs_hist[ui].ret, r_ufs_hist[ui].t_out ? 0 : 1,
						 r_ufs_hist[ui].pid, r_ufs_hist[ui].comm);
		}
		{
			int si;

			for (si = 0; si < 16; si++)
				if (r_supp_hist[si].stamp)
					pr_emerg("R-PTL: SUPPREQ age_j=%lu func=0x%x num=%lu pid=%d comm=%s\n",
						 snap_j - r_supp_hist[si].stamp, r_supp_hist[si].func,
						 r_supp_hist[si].num, r_supp_hist[si].pid,
						 r_supp_hist[si].comm);
		}
		for (hi3 = 0; hi3 < nr_cpu_ids && hi3 < NR_CPUS; hi3++)
			if (r_irqoff_last[hi3]) {
				/* R-PTLFIX: EVT irqoff is the LAST outermost irq-disable event,
				 * NOT current state.  Report last irqon age and derive off_now:
				 * irqoff_last > irqon_last -> still off; irqon_last > irqoff_last
				 * -> already restored; equal/0 -> ambiguous (same jiffy / no irqon).
				 */
				long __aon = r_irqon_last[hi3] ? (long)(snap_j - r_irqon_last[hi3]) : -1L;
				int __off = r_irqoff_last[hi3] > r_irqon_last[hi3] ? 1 :
					    (r_irqon_last[hi3] && r_irqon_last[hi3] > r_irqoff_last[hi3] ? 0 : -1);

				pr_emerg("R-PTL: EVT irqoff cpu=%d age_j=%lu age_on_j=%ld off_now=%d pid=%d comm=%s pc=0x%x caller=%pS\n",
					 hi3, snap_j - r_irqoff_last[hi3], __aon, __off, r_irqoff_pid[hi3],
					 r_irqoff_comm[hi3], (unsigned int)r_irqoff_pc[hi3],
					 (void *)r_irqoff_ret[hi3]);
				pr_emerg("R-PTL: EVT irqoff1 cpu=%d caller1=%pS\n", hi3,
					 (void *)r_irqoff_ret1[hi3]);
			}
		for (hi3 = 0; hi3 < nr_cpu_ids && hi3 < NR_CPUS; hi3++)
			if (r_pc2fo[hi3].stamp)
				pr_emerg("R-PTL: EVT pc cpu=%d age_j=%lu fbc=%px count=%lld caller=%pS\n",
					 hi3, snap_j - r_pc2fo[hi3].stamp, r_pc2fo[hi3].fbc,
					 r_pc2fo[hi3].count, (void *)r_pc2fo[hi3].ret);
		for (hi3 = 0; hi3 < nr_cpu_ids && hi3 < NR_CPUS; hi3++)
			if (r_slubw[hi3].stamp) {
				u32 v = r_slubw[hi3].lock ? *(u32 *)r_slubw[hi3].lock : 0;

				pr_emerg("R-PTL: SLUBW cpu=%d age_j=%lu lock=%px val=0x%x owner_cpu=%d pid=%d comm=%s\n",
					 hi3, snap_j - r_slubw[hi3].stamp, r_slubw[hi3].lock, v,
					 (int)(((v >> 18) & 0x3fff) - 1),
					 r_slubw[hi3].pid, r_slubw[hi3].comm);
			}
		for (hi3 = 0; hi3 < nr_cpu_ids && hi3 < NR_CPUS; hi3++)
			if (r_exitk2[hi3].stamp)
				pr_emerg("R-PTL: EXITK2 cpu=%d age_j=%lu pstate=0x%lx irqs_en=%d pid=%d comm=%s\n",
					 hi3, snap_j - r_exitk2[hi3].stamp, r_exitk2[hi3].pstate,
					 (int)!(r_exitk2[hi3].pstate & 0x80UL), r_exitk2[hi3].pid,
					 r_exitk2[hi3].comm);
		for (hi3 = 0; hi3 < nr_cpu_ids && hi3 < NR_CPUS; hi3++)
			if (r_waitw[hi3].stamp) {
				u32 wv = r_waitw[hi3].val;

				pr_emerg("R-PTL: WAITW cpu=%d age_j=%lu x=%px lock=%px val=0x%x owner_cpu=%d pid=%d comm=%s ra0=%pS ra1=%pS\n",
					 hi3, snap_j - r_waitw[hi3].stamp, r_waitw[hi3].x,
					 r_waitw[hi3].lock, wv, (int)(((wv >> 18) & 0x3fff) - 1),
					 r_waitw[hi3].pid, r_waitw[hi3].comm,
					 (void *)r_waitw[hi3].ra0, (void *)r_waitw[hi3].ra1);
			}
		for (hi3 = 0; hi3 < nr_cpu_ids && hi3 < NR_CPUS; hi3++)
			if (r_exitk[hi3].stamp)
				pr_emerg("R-PTL: EXITK cpu=%d age_j=%lu pstate=0x%lx irqs_en=%d pid=%d comm=%s\n",
					 hi3, snap_j - r_exitk[hi3].stamp, r_exitk[hi3].pstate,
					 (int)!(r_exitk[hi3].pstate & 0x80UL), r_exitk[hi3].pid,
					 r_exitk[hi3].comm);
		for (hi3 = 0; hi3 < nr_cpu_ids && hi3 < NR_CPUS; hi3++)
			if (r_irqon_last[hi3])
				pr_emerg("R-PTL: EVT irqon cpu=%d age_j=%lu flags=0x%lx caller=%pS\n",
					 hi3, snap_j - r_irqon_last[hi3], r_irqon_flags[hi3],
					 (void *)r_irqon_ret[hi3]);
	}
	{
		int hi2;

		for (hi2 = 0; hi2 < nr_cpu_ids && hi2 < NR_CPUS; hi2++)
			pr_emerg("R-PTL: EVT hrt cpu=%d age_j=%lu cnt=%d\n", hi2,
				 r_hrt_last[hi2] ? snap_j - r_hrt_last[hi2] : 0UL,
				 r_hrt_cnt[hi2]);
	}
	{
		extern int rcu_expedited, rcu_normal;
		extern bool rcu_gp_is_expedited(void);

		pr_emerg("R-PTL: RCUMODE exp=%d normal=%d gp_is_exp=%d\n",
			 rcu_expedited, rcu_normal, (int)rcu_gp_is_expedited());
	}
	{ extern void r_spin2_show(void); r_spin2_show(); }
	{
		struct task_struct *p;

		/* R-DTASK3: dump all D tasks (capped) + supplicant/optee tasks regardless of state */
		rcu_read_lock();
		{
			int dcount = 0, ocount = 0;

			for_each_process(p) {
				bool isd = !!(READ_ONCE(p->__state) & TASK_UNINTERRUPTIBLE);
				bool issup = r_is_supp_comm(p->comm);

				if (!isd && !issup)
					continue;
				if (isd && !r_is_dtask_comm(p->comm)) {
					if (dcount >= 12)
						continue;
					dcount++;
					ocount++;
				}
				pr_emerg("R-PTL: DTASK pid=%d comm=%s state=0x%x\n",
					 p->pid, p->comm, (unsigned int)p->__state);
				show_stack(p, NULL, KERN_EMERG);
				sched_show_task(p);
				if (strstr(p->comm, "supplicant")) {
					struct task_struct *t;

					for_each_thread(p, t) {
						pr_emerg("R-PTL: DTHR pid=%d comm=%s state=0x%x\n",
							 t->pid, t->comm, (unsigned int)t->__state);
						show_stack(t, NULL, KERN_EMERG);
					}
				}
			}
			pr_emerg("R-PTL: DTASK3 done otherD=%d\n", ocount);
		}
		rcu_read_unlock();
	}
	pr_emerg("R-PTL: CURTASK cpu=%d pid=%d comm=%s\n", raw_smp_processor_id(), current->pid, current->comm);
	show_stack(current, NULL, KERN_EMERG);
	pr_emerg("R-PTL: dump end snap=#%lu snap_j=%lu now_j=%lu lag_j=%lu\n", r_snap_no, snap_j, jiffies, jiffies - snap_j);
}
EXPORT_SYMBOL_GPL(r_ptl_dump);


/*
 * If a p?d_bad entry is found while walking page tables, report
 * the error, before resetting entry to p?d_none.  Usually (but
 * very seldom) called out from the p?d_none_or_clear_bad macros.
 */

void pgd_clear_bad(pgd_t *pgd)
{
	pgd_ERROR(*pgd);
	pgd_clear(pgd);
}

#ifndef __PAGETABLE_P4D_FOLDED
void p4d_clear_bad(p4d_t *p4d)
{
	p4d_ERROR(*p4d);
	p4d_clear(p4d);
}
#endif

#ifndef __PAGETABLE_PUD_FOLDED
void pud_clear_bad(pud_t *pud)
{
	pud_ERROR(*pud);
	pud_clear(pud);
}
#endif

/*
 * Note that the pmd variant below can't be stub'ed out just as for p4d/pud
 * above. pmd folding is special and typically pmd_* macros refer to upper
 * level even when folded
 */
void pmd_clear_bad(pmd_t *pmd)
{
	pmd_ERROR(*pmd);
	pmd_clear(pmd);
}
EXPORT_SYMBOL_GPL(pmd_clear_bad);

#ifndef __HAVE_ARCH_PTEP_SET_ACCESS_FLAGS
/*
 * Only sets the access flags (dirty, accessed), as well as write
 * permission. Furthermore, we know it always gets set to a "more
 * permissive" setting, which allows most architectures to optimize
 * this. We return whether the PTE actually changed, which in turn
 * instructs the caller to do things like update__mmu_cache.  This
 * used to be done in the caller, but sparc needs minor faults to
 * force that call on sun4c so we changed this macro slightly
 */
int ptep_set_access_flags(struct vm_area_struct *vma,
			  unsigned long address, pte_t *ptep,
			  pte_t entry, int dirty)
{
	int changed = !pte_same(ptep_get(ptep), entry);
	if (changed) {
		set_pte_at(vma->vm_mm, address, ptep, entry);
		flush_tlb_fix_spurious_fault(vma, address, ptep);
	}
	return changed;
}
#endif

#ifndef __HAVE_ARCH_PTEP_CLEAR_YOUNG_FLUSH
int ptep_clear_flush_young(struct vm_area_struct *vma,
			   unsigned long address, pte_t *ptep)
{
	int young;
	young = ptep_test_and_clear_young(vma, address, ptep);
	if (young)
		flush_tlb_page(vma, address);
	return young;
}
#endif

#ifndef __HAVE_ARCH_PTEP_CLEAR_FLUSH
pte_t ptep_clear_flush(struct vm_area_struct *vma, unsigned long address,
		       pte_t *ptep)
{
	struct mm_struct *mm = (vma)->vm_mm;
	pte_t pte;
	pte = ptep_get_and_clear(mm, address, ptep);
	if (pte_accessible(mm, pte))
		flush_tlb_page(vma, address);
	return pte;
}
#endif

#ifdef CONFIG_TRANSPARENT_HUGEPAGE

#ifndef __HAVE_ARCH_PMDP_SET_ACCESS_FLAGS
int pmdp_set_access_flags(struct vm_area_struct *vma,
			  unsigned long address, pmd_t *pmdp,
			  pmd_t entry, int dirty)
{
	int changed = !pmd_same(*pmdp, entry);
	VM_BUG_ON(address & ~HPAGE_PMD_MASK);
	if (changed) {
		set_pmd_at(vma->vm_mm, address, pmdp, entry);
		flush_pmd_tlb_range(vma, address, address + HPAGE_PMD_SIZE);
	}
	return changed;
}
#endif

#ifndef __HAVE_ARCH_PMDP_CLEAR_YOUNG_FLUSH
int pmdp_clear_flush_young(struct vm_area_struct *vma,
			   unsigned long address, pmd_t *pmdp)
{
	int young;
	VM_BUG_ON(address & ~HPAGE_PMD_MASK);
	young = pmdp_test_and_clear_young(vma, address, pmdp);
	if (young)
		flush_pmd_tlb_range(vma, address, address + HPAGE_PMD_SIZE);
	return young;
}
#endif

#ifndef __HAVE_ARCH_PMDP_HUGE_CLEAR_FLUSH
pmd_t pmdp_huge_clear_flush(struct vm_area_struct *vma, unsigned long address,
			    pmd_t *pmdp)
{
	pmd_t pmd;
	VM_BUG_ON(address & ~HPAGE_PMD_MASK);
	VM_BUG_ON(pmd_present(*pmdp) && !pmd_trans_huge(*pmdp) &&
			   !pmd_devmap(*pmdp));
	pmd = pmdp_huge_get_and_clear(vma->vm_mm, address, pmdp);
	flush_pmd_tlb_range(vma, address, address + HPAGE_PMD_SIZE);
	return pmd;
}

#ifdef CONFIG_HAVE_ARCH_TRANSPARENT_HUGEPAGE_PUD
pud_t pudp_huge_clear_flush(struct vm_area_struct *vma, unsigned long address,
			    pud_t *pudp)
{
	pud_t pud;

	VM_BUG_ON(address & ~HPAGE_PUD_MASK);
	VM_BUG_ON(!pud_trans_huge(*pudp) && !pud_devmap(*pudp));
	pud = pudp_huge_get_and_clear(vma->vm_mm, address, pudp);
	flush_pud_tlb_range(vma, address, address + HPAGE_PUD_SIZE);
	return pud;
}
#endif
#endif

#ifndef __HAVE_ARCH_PGTABLE_DEPOSIT
void pgtable_trans_huge_deposit(struct mm_struct *mm, pmd_t *pmdp,
				pgtable_t pgtable)
{
	assert_spin_locked(pmd_lockptr(mm, pmdp));

	/* FIFO */
	if (!pmd_huge_pte(mm, pmdp))
		INIT_LIST_HEAD(&pgtable->lru);
	else
		list_add(&pgtable->lru, &pmd_huge_pte(mm, pmdp)->lru);
	pmd_huge_pte(mm, pmdp) = pgtable;
}
#endif

#ifndef __HAVE_ARCH_PGTABLE_WITHDRAW
/* no "address" argument so destroys page coloring of some arch */
pgtable_t pgtable_trans_huge_withdraw(struct mm_struct *mm, pmd_t *pmdp)
{
	pgtable_t pgtable;

	assert_spin_locked(pmd_lockptr(mm, pmdp));

	/* FIFO */
	pgtable = pmd_huge_pte(mm, pmdp);
	pmd_huge_pte(mm, pmdp) = list_first_entry_or_null(&pgtable->lru,
							  struct page, lru);
	if (pmd_huge_pte(mm, pmdp))
		list_del(&pgtable->lru);
	return pgtable;
}
#endif

#ifndef __HAVE_ARCH_PMDP_INVALIDATE
pmd_t pmdp_invalidate(struct vm_area_struct *vma, unsigned long address,
		     pmd_t *pmdp)
{
	pmd_t old = pmdp_establish(vma, address, pmdp, pmd_mkinvalid(*pmdp));
	flush_pmd_tlb_range(vma, address, address + HPAGE_PMD_SIZE);
	return old;
}
#endif

#ifndef __HAVE_ARCH_PMDP_INVALIDATE_AD
pmd_t pmdp_invalidate_ad(struct vm_area_struct *vma, unsigned long address,
			 pmd_t *pmdp)
{
	return pmdp_invalidate(vma, address, pmdp);
}
#endif

#ifndef pmdp_collapse_flush
pmd_t pmdp_collapse_flush(struct vm_area_struct *vma, unsigned long address,
			  pmd_t *pmdp)
{
	/*
	 * pmd and hugepage pte format are same. So we could
	 * use the same function.
	 */
	pmd_t pmd;

	VM_BUG_ON(address & ~HPAGE_PMD_MASK);
	VM_BUG_ON(pmd_trans_huge(*pmdp));
	pmd = pmdp_huge_get_and_clear(vma->vm_mm, address, pmdp);

	/* collapse entails shooting down ptes not pmd */
	flush_tlb_range(vma, address, address + HPAGE_PMD_SIZE);
	return pmd;
}
#endif

/* arch define pte_free_defer in asm/pgalloc.h for its own implementation */
#ifndef pte_free_defer
static void pte_free_now(struct rcu_head *head)
{
	struct page *page;

	page = container_of(head, struct page, rcu_head);
	pte_free(NULL /* mm not passed and not used */, (pgtable_t)page);
}

void pte_free_defer(struct mm_struct *mm, pgtable_t pgtable)
{
	struct page *page;

	page = pgtable;
	call_rcu(&page->rcu_head, pte_free_now);
}
#endif /* pte_free_defer */
#endif /* CONFIG_TRANSPARENT_HUGEPAGE */

#if defined(CONFIG_GUP_GET_PXX_LOW_HIGH) && \
	(defined(CONFIG_SMP) || defined(CONFIG_PREEMPT_RCU))
/*
 * See the comment above ptep_get_lockless() in include/linux/pgtable.h:
 * the barriers in pmdp_get_lockless() cannot guarantee that the value in
 * pmd_high actually belongs with the value in pmd_low; but holding interrupts
 * off blocks the TLB flush between present updates, which guarantees that a
 * successful __pte_offset_map() points to a page from matched halves.
 */
static unsigned long pmdp_get_lockless_start(void)
{
	unsigned long irqflags;

	local_irq_save(irqflags);
	return irqflags;
}
static void pmdp_get_lockless_end(unsigned long irqflags)
{
	local_irq_restore(irqflags);
}
#else
static unsigned long pmdp_get_lockless_start(void) { return 0; }
static void pmdp_get_lockless_end(unsigned long irqflags) { }
#endif

pte_t *__pte_offset_map(pmd_t *pmd, unsigned long addr, pmd_t *pmdvalp)
{
	unsigned long irqflags;
	pmd_t pmdval;

	rcu_read_lock();
	irqflags = pmdp_get_lockless_start();
	pmdval = pmdp_get_lockless(pmd);
	pmdp_get_lockless_end(irqflags);

	if (pmdvalp)
		*pmdvalp = pmdval;
	if (unlikely(pmd_none(pmdval) || is_pmd_migration_entry(pmdval)))
		goto nomap;
	if (unlikely(pmd_trans_huge(pmdval) || pmd_devmap(pmdval)))
		goto nomap;
	if (unlikely(pmd_bad(pmdval))) {
		pmd_clear_bad(pmd);
		goto nomap;
	}
	return __pte_map(&pmdval, addr);
nomap:
	rcu_read_unlock();
	return NULL;
}

pte_t *pte_offset_map_nolock(struct mm_struct *mm, pmd_t *pmd,
			     unsigned long addr, spinlock_t **ptlp)
{
	pmd_t pmdval;
	pte_t *pte;

	pte = __pte_offset_map(pmd, addr, &pmdval);
	if (likely(pte))
		*ptlp = pte_lockptr(mm, &pmdval);
	return pte;
}

/*
 * pte_offset_map_lock(mm, pmd, addr, ptlp), and its internal implementation
 * __pte_offset_map_lock() below, is usually called with the pmd pointer for
 * addr, reached by walking down the mm's pgd, p4d, pud for addr: either while
 * holding mmap_lock or vma lock for read or for write; or in truncate or rmap
 * context, while holding file's i_mmap_lock or anon_vma lock for read (or for
 * write). In a few cases, it may be used with pmd pointing to a pmd_t already
 * copied to or constructed on the stack.
 *
 * When successful, it returns the pte pointer for addr, with its page table
 * kmapped if necessary (when CONFIG_HIGHPTE), and locked against concurrent
 * modification by software, with a pointer to that spinlock in ptlp (in some
 * configs mm->page_table_lock, in SPLIT_PTLOCK configs a spinlock in table's
 * struct page).  pte_unmap_unlock(pte, ptl) to unlock and unmap afterwards.
 *
 * But it is unsuccessful, returning NULL with *ptlp unchanged, if there is no
 * page table at *pmd: if, for example, the page table has just been removed,
 * or replaced by the huge pmd of a THP.  (When successful, *pmd is rechecked
 * after acquiring the ptlock, and retried internally if it changed: so that a
 * page table can be safely removed or replaced by THP while holding its lock.)
 *
 * pte_offset_map(pmd, addr), and its internal helper __pte_offset_map() above,
 * just returns the pte pointer for addr, its page table kmapped if necessary;
 * or NULL if there is no page table at *pmd.  It does not attempt to lock the
 * page table, so cannot normally be used when the page table is to be updated,
 * or when entries read must be stable.  But it does take rcu_read_lock(): so
 * that even when page table is racily removed, it remains a valid though empty
 * and disconnected table.  Until pte_unmap(pte) unmaps and rcu_read_unlock()s
 * afterwards.
 *
 * pte_offset_map_nolock(mm, pmd, addr, ptlp), above, is like pte_offset_map();
 * but when successful, it also outputs a pointer to the spinlock in ptlp - as
 * pte_offset_map_lock() does, but in this case without locking it.  This helps
 * the caller to avoid a later pte_lockptr(mm, *pmd), which might by that time
 * act on a changed *pmd: pte_offset_map_nolock() provides the correct spinlock
 * pointer for the page table that it returns.  In principle, the caller should
 * recheck *pmd once the lock is taken; in practice, no callsite needs that -
 * either the mmap_lock for write, or pte_same() check on contents, is enough.
 *
 * Note that free_pgtables(), used after unmapping detached vmas, or when
 * exiting the whole mm, does not take page table lock before freeing a page
 * table, and may not use RCU at all: "outsiders" like khugepaged should avoid
 * pte_offset_map() and co once the vma is detached from mm or mm_users is zero.
 */
pte_t *__pte_offset_map_lock(struct mm_struct *mm, pmd_t *pmd,
			     unsigned long addr, spinlock_t **ptlp)
{
	spinlock_t *ptl;
	pmd_t pmdval;
	pte_t *pte;
again:
	pte = __pte_offset_map(pmd, addr, &pmdval);
	if (unlikely(!pte))
		return pte;
	ptl = pte_lockptr(mm, &pmdval);
	{
		int c = raw_smp_processor_id();
		if (spin_is_locked(ptl))
			r_ptl_set(&r_ptl_wait[c], ptl);
	}
	/* R-LONG: R-SPIN self-timed spin; >30s dump (no panic ever) */
	if (!spin_trylock(ptl)) {
		u64 t0 = ktime_get_mono_fast_ns();
		u64 last_dump = 0;
		int dumps = 0;

		for (;;) {
			u64 d;

			if (spin_trylock(ptl))
				break;
			d = ktime_get_mono_fast_ns() - t0;
			if (d > 30000000000ULL &&
			    (!last_dump || d - last_dump > 3000000000ULL)) {
				last_dump = d;
				r_hang_flag = 1; /* R-HANGFLAG */
				pr_emerg("R-SPIN: ptl spin %llu ms: lock=%px val=0x%x cpu=%d pid=%d comm=%s dump#%d\n",
					 d / 1000000ULL, ptl, *(u32 *)ptl, raw_smp_processor_id(),
					 current->pid, current->comm, dumps + 1);
				r_ptl_dump();
				dumps++;
			}
			cpu_relax();
		}
	}
	{
		int c = raw_smp_processor_id();
		r_ptl_set(&r_ptl_hold[c], ptl);
		if (r_ptl_wait[c].lock == ptl)
			r_ptl_wait[c].lock = NULL;
	}
	if (likely(pmd_same(pmdval, pmdp_get_lockless(pmd)))) {
		*ptlp = ptl;
		return pte;
	}
	pte_unmap_unlock(pte, ptl);
	goto again;
}
EXPORT_SYMBOL_GPL(__pte_offset_map_lock);
