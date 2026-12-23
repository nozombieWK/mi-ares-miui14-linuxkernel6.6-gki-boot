// SPDX-License-Identifier: GPL-2.0
/*
 * R-ANDROID3 boot timer + persistent diagnostics (DUAL2i / DUAL1i).
 *
 * v1: timeout -> process summary -> panic.
 * v2: + incremental kmsg snapshot to /metadata (or /cache) + usermodehelper state.
 * v3 (R-ANDROID3):
 *   - diag target probing: try several candidate roots (incl. /proc/1/root/... in
 *     case kernel threads still see the initramfs root), log each errno once to
 *     kmsg so the console log tells us why a write failed (SELinux? path?).
 *   - at timeout, in addition to the file snapshot, print a KEYWORD-FILTERED
 *     excerpt of the full kernel log to the console (so even if all file writes
 *     fail, the 256KB ramoops console shows zygote/init/service lines; pairs with
 *     printk.devkmsg=on on the cmdline which un-rate-limits init's kmsg lines).
 *   - keeps: timeout ms, 10s kmsg delta snapshots, 45s state helper, panic.
 */
#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/init.h>
#include <linux/workqueue.h>
#include <linux/sched/signal.h>
#include <linux/sched/task.h>
#include <linux/fs.h>
#include <linux/file.h>
#include <linux/uaccess.h>
#include <linux/string.h>
#include <linux/delay.h>
#include <linux/vmalloc.h>
#include <linux/kmsg_dump.h>
#include <linux/umh.h>
#include <linux/stdarg.h>
#include <linux/sprintf.h>
#include <linux/timekeeping.h>
#include <linux/hrtimer.h>
#include <linux/io.h>
#include <linux/interrupt.h>
#include <linux/smp.h>
#include <linux/reboot.h>
#include <linux/slab.h>
#include <linux/statfs.h>
#include <linux/mount.h>
#include <linux/path.h>
#include <linux/namei.h>
#include <linux/dcache.h>
#include <linux/fdtable.h>
#include <linux/sched/task.h>
#include <linux/mm.h>
#include <asm/ptrace.h>
#include <linux/timer.h>
#include <linux/fcntl.h>
#include <linux/sched/debug.h>

MODULE_IMPORT_NS(VFS_internal_I_am_really_a_filesystem_and_am_NOT_a_driver);

static int timeout_ms = 200000;
module_param(timeout_ms, int, 0644);
static int diag = 1;
module_param(diag, int, 0644);
static int diag_interval_ms = 10000;
module_param(diag_interval_ms, int, 0644);
static int state_interval_ms = 45000;
module_param(state_interval_ms, int, 0644);
static int post_delay_ms = 3000;
module_param(post_delay_ms, int, 0644);
/* disp-port 2t13: allow skipping the blocking state helper (logcat/ps/getprop)
 * at timeout so that panic is not delayed by ~170s during a UFS storm. */
static int state_helper = 1;
module_param(state_helper, int, 0644);
static int dump_filtered = 1;
module_param(dump_filtered, int, 0644);
/* v7 (R-MIRIC1): remove /dev/block/by-name/gsort during early boot so that the
 * vendor MI_RIC daemon (-r, started on sys.boot_completed=1) fails to open the
 * gsort block device and exits immediately instead of spinning in the kernel.
 */
static int gsort_rm = 1;
module_param(gsort_rm, int, 0644);
/* v8 (R-MIRIC2): also kill any task named "MI_RIC" every second.  The gsort
 * symlink removal (v7) is unreliable because a kworker's path root is the
 * initial ramfs, not Android's root.  mi_ric_run sleeps 15 s before its first
 * gsort read, so a 1 s killer always catches it; if init restarts the service
 * it sleeps 15 s again.
 */
static int miric_kill = 1;
module_param(miric_kill, int, 0644);
/* v13: keep MiTEE HAL tasks alive for /proc diagnostics (state helper rproc dump)
 * by setting mitee_kill=0 (via modules.options).  Default 1 = old behaviour.
 */
static int mitee_kill = 1;
module_param(mitee_kill, int, 0644);
/* v18: default OFF - the v17 r_task_extra() (d_path + access_process_vm) coincided with
 * UFS error storms; keep the code but only run it when task_extra=1.
 */
static int task_extra = 0;
module_param(task_extra, int, 0644);
/* v19: gate the periodic R-TASK print (task_diag=0 -> no per-10s R-TASK spam,
 * for the normal/usable build).
 */
static int task_diag = 1;
module_param(task_diag, int, 0644);

#define R_KBUF_SZ (8 * 1024 * 1024)
/* candidate directories, in order (first writable wins and is sticky) */
static const char *const r_dirs[] = {
	"/metadata",
	"/proc/1/root/metadata",
	"/cache",
	"/proc/1/root/cache",
	"/data/local/tmp",
	"/proc/1/root/data/local/tmp",
};

static struct delayed_work r_android_timer;
static struct delayed_work r_diag_work;
static struct delayed_work r_state_work;
static struct delayed_work r_gsort_work;
static int r_gsort_ticks;
static bool r_gsort_was_present;
static struct delayed_work r_miric_work;
static int r_miric_kills;
static unsigned long r_task_diag_last;
static char *r_kbuf;
static struct kmsg_dump_iter r_iter;
static bool r_iter_init;
static DEFINE_MUTEX(r_diag_lock);
static int r_target = -1;      /* index into r_dirs, -1 = not yet picked */
static bool r_timeout_done;
static bool r_probe_logged;

static unsigned long r_up_s(void)
{
	struct timespec64 ts;

	ktime_get_boottime_ts64(&ts);
	return (unsigned long)ts.tv_sec;
}

static int r_write_one(const char *dir, const char *name, const char *buf, size_t len)
{
	char path[192];
	struct file *f;
	loff_t pos;
	ssize_t ret;

	scnprintf(path, sizeof(path), "%s/%s", dir, name);
	f = filp_open(path, O_WRONLY | O_CREAT | O_APPEND, 0644);
	if (IS_ERR(f))
		return PTR_ERR(f);
	pos = i_size_read(file_inode(f));
	ret = kernel_write(f, buf, len, &pos);
	vfs_fsync(f, 0);
	filp_close(f, NULL);
	if (ret != (ssize_t)len)
		return ret < 0 ? (int)ret : -EIO;
	return 0;
}

/* append name to the chosen target; on first calls log every candidate's errno */
static int r_diag_append(const char *name, const char *buf, size_t len)
{
	int i, rc;

	if (r_target >= 0) {
		rc = r_write_one(r_dirs[r_target], name, buf, len);
		if (!rc)
			return 0;
		pr_err("R-ANDROID3: diag write to %s/%s failed rc=%d, re-pick target\n",
		       r_dirs[r_target], name, rc);
		r_target = -1;
		return rc;
	}
	for (i = 0; i < (int)ARRAY_SIZE(r_dirs); i++) {
		rc = r_write_one(r_dirs[i], name, buf, len);
		if (!rc) {
			r_target = i;
			pr_err("R-ANDROID3: diag target = %s (wrote %zu bytes)\n",
			       r_dirs[i], len);
			return 0;
		}
		if (!r_probe_logged)
			pr_err("R-ANDROID3: diag probe %s -> rc=%d\n", r_dirs[i], rc);
	}
	r_probe_logged = true;
	return -ENOENT;
}

static bool r_comm_is(const struct task_struct *p, const char *name)
{
	return strcmp(p->comm, name) == 0;
}

static void r_proc_summary(char *buf, int sz, bool *has)
{
	struct task_struct *p;
	int off = 0, n = 0;
	bool zy = false, zy64 = false, sys = false, serv = false, logd = false,
	     vold = false, adbd = false, init = false, kst = false, hws = false,
	     tee = false, km = false, gk = false, apex = false, netd = false, sd = false;

	rcu_read_lock();
	for_each_process(p) {
		if (r_comm_is(p, "zygote")) zy = true;
		if (r_comm_is(p, "zygote64")) zy64 = true;
		if (r_comm_is(p, "system_server")) sys = true;
		if (r_comm_is(p, "servicemanager")) serv = true;
		if (r_comm_is(p, "logd")) logd = true;
		if (r_comm_is(p, "vold")) vold = true;
		if (r_comm_is(p, "adbd")) adbd = true;
		if (r_comm_is(p, "init")) init = true;
		if (r_comm_is(p, "keystore2")) kst = true;
		if (r_comm_is(p, "hwservicemanager")) hws = true;
		if (r_comm_is(p, "tee-supplicant")) tee = true;
		if (strstr(p->comm, "keymaster")) km = true;
		if (r_comm_is(p, "gatekeeperd") || r_comm_is(p, "gatekeeper-1-0")) gk = true;
		if (r_comm_is(p, "apexd")) apex = true;
		if (r_comm_is(p, "netd")) netd = true;
		if (r_comm_is(p, "statsd")) sd = true;
		if (n < 180 && off < sz - 40) {
			off += scnprintf(buf + off, sz - off, "%s(%d) ", p->comm, p->pid);
			n++;
		}
	}
	rcu_read_unlock();
	has[0] = init; has[1] = zy || zy64; has[2] = sys; has[3] = serv; has[4] = logd;
	has[5] = vold; has[6] = adbd; has[7] = kst; has[8] = hws; has[9] = tee;
	has[10] = km; has[11] = gk; has[12] = apex; has[13] = netd; has[14] = sd;
}

/* collect NEW kmsg records from iter into out; returns bytes collected */
static size_t r_kmsg_collect(struct kmsg_dump_iter *iter, char *out, size_t max)
{
	char *line;
	size_t len, off = 0;
	int guard = 0;

	line = kmalloc(4096, GFP_KERNEL);
	if (!line)
		return 0;
	while (off + 4100 < max &&
	       kmsg_dump_get_line(iter, true, line, 4095, &len)) {
		if (len == 0) {
			iter->cur_seq++;
			continue;
		}
		if (len > 4095)
			len = 4095;
		if (off + len > max)
			break;
		memcpy(out + off, line, len);
		off += len;
		if (++guard > 400000)
			break;
	}
	kfree(line);
	return off;
}

/* delta snapshot: append new kmsg records; commits iterator only on success */
static bool r_diag_snapshot(const char *tag)
{
	unsigned long up;
	size_t off, n;
	bool has[16];
	struct kmsg_dump_iter it;
	int rc;

	if (!diag || !r_kbuf)
		return false;
	up = r_up_s();
	mutex_lock(&r_diag_lock);
	if (!r_iter_init) {
		kmsg_dump_rewind(&r_iter);
		r_iter_init = true;
	}
	it = r_iter;
	off = scnprintf(r_kbuf, 4096,
			"===== R-DIAG %s uptime=%lus =====\n", tag, up);
	r_proc_summary(r_kbuf + off, 8192, has);
	off += strlen(r_kbuf + off);
	off += scnprintf(r_kbuf + off, 1024,
		"\nR-ANDROID3: init=%d zygote=%d system_server=%d servicemanager=%d logd=%d vold=%d adbd=%d keystore2=%d hwservicemanager=%d tee-supplicant=%d keymaster_comm=%d gatekeeper=%d apexd=%d netd=%d statsd=%d\n",
		has[0], has[1], has[2], has[3], has[4], has[5], has[6], has[7], has[8],
		has[9], has[10], has[11], has[12], has[13], has[14]);
	n = r_kmsg_collect(&it, r_kbuf + off, R_KBUF_SZ - off);
	rc = r_diag_append("r_diag_kmsg.txt", r_kbuf, off + n);
	if (!rc)
		r_iter = it;
	mutex_unlock(&r_diag_lock);
	return rc == 0;
}

/* ---- filtered console dump of the whole kmsg ring (timeout only) -------- */

static const char *const r_keys[] = {
	"zygote", "system_server", "Service '", "received signal", "exited with",
	"wait_for_prop", "class_start", "odsign", "apexd.status", "crypto",
	"vold", "avc", "tombstone", "debuggerd", "crash_dump",
	"SECCOMP", "seccomp", "SIGSEGV", "SIGABRT", "killed by", "sanitize",
	"Fatal", "FATAL", "fatal", "not found", "No such", "Permission denied",
	"R-ADB", "R-ANDROID3", "R-DIAG", "musb", "mtu3", "udc", "UDC", "extcon",
	"R-PROC", "R-TASK", "R-TASK-END",
};

/* GPU / mali / firmware related lines (v4): printed as a SECOND, last dump so
 * that the tail of the console ring (what survives) definitely contains them.
 */
static const char *const r_gpu_keys[] = {
	"mali", "Mali", "kbase", "GPU", "gpufreq", "GPUFREQ", "ged_", "sspm",
	"SSPM", "firmware", "valhall", "WA blob", "Probed", "devfreq",
	"mtcmos", "MTCMOS", "SYS_MFG", "clkmgr", "gpueb", "MTK_GPU", "mfgcfg",
	"r_kglog", "R-GPU", "firmware_class",
};

/* v6: DRM / atomic-commit error lines (HWC blankDisplay atomic -EINVAL debugging).
 * Printed as the LAST dump so the tail of the console ring holds them.
 */
static const char *const r_drm_keys[] = {
	"DDPPR_ERR", "DDPF_ERR", "DDP_ERR", "DDPMSG", "drm_err", "DRM_ERROR",
	"atomic", "Atomic", "EINVAL", "waitNextVsync", "vblank", "VBLANK",
	"HRT", "blankDisplay", "SKIP_CONFIG", "mtk_drm", "mediatek-drm",
	"mtk_atomic", "atomic_check", "crtc", "CRTC", "plane state", "PLANE_PROP",
	"HLT", "hrt", "disp",
};

static bool r_line_interesting(const char *s, size_t len,
			       const char *const *keys, int nkeys)
{
	size_t i;
	int k;

	for (k = 0; k < nkeys; k++) {
		size_t kl = strlen(keys[k]);
		if (kl > len)
			continue;
		for (i = 0; i + kl <= len; i++) {
			if (memcmp(s + i, keys[k], kl) == 0)
				return true;
		}
	}
	return false;
}

static void r_dump_filtered_console_ex(const char *const *keys, int nkeys,
				       const char *tag, size_t cap)
{
	struct kmsg_dump_iter iter;
	char *full, *line;
	size_t total, off, used = 0;
	int guard = 0, nlines = 0, nprinted = 0;

	if (!dump_filtered || !r_kbuf)
		return;
	full = vmalloc(4 * 1024 * 1024);
	if (!full)
		return;
	kmsg_dump_rewind(&iter);
	total = r_kmsg_collect(&iter, full, 4 * 1024 * 1024);
	if (!total) {
		vfree(full);
		return;
	}
	pr_emerg("R-ANDROID3: ===== %s KMSG DUMP (%zu bytes ring, keys=%d) =====\n",
		 tag, total, nkeys);
	line = kmalloc(4096, GFP_KERNEL);
	if (!line) {
		vfree(full);
		return;
	}
	off = 0;
	while (off < total && guard++ < 400000) {
		size_t e = off;
		size_t ll;

		while (e < total && full[e] != '\n')
			e++;
		ll = e - off + (e < total ? 1 : 0);
		if (ll > 0 && ll < 4000 &&
		    r_line_interesting(full + off, ll, keys, nkeys)) {
			memcpy(line, full + off, ll);
			line[ll] = 0;
			pr_emerg("%s", line);
			used += ll;
			nprinted++;
			if (used > cap || nprinted > 2200)
				break;
		}
		nlines++;
		off = e + 1;
	}
	pr_emerg("R-ANDROID3: ===== END %s DUMP (lines=%d printed=%d bytes=%zu) =====\n",
		 tag, nlines, nprinted, used);
	kfree(line);
	vfree(full);
}

static void r_dump_filtered_console(void)
{
	r_dump_filtered_console_ex(r_keys, (int)ARRAY_SIZE(r_keys),
				   "FILTERED", 150000);
	/* printed last so the tail of the console ring (which is what survives
	 * in console-ramoops) contains the GPU/kbase/firmware lines.
	 * v18: when mitee_kill==0 (MiTEE HAL diagnostic run) skip the two big
	 * dumps (120KB+80KB) - they evicted the R-TASK/FILTERED lines from the
	 * 256KB console ring.
	 */
	if (mitee_kill) {
		r_dump_filtered_console_ex(r_gpu_keys, (int)ARRAY_SIZE(r_gpu_keys),
					   "GPU", 120000);
		r_dump_filtered_console_ex(r_drm_keys, (int)ARRAY_SIZE(r_drm_keys),
					   "DRM", 80000);
	} else {
		pr_emerg("R-ANDROID3: v18 mitee_kill=0 -> skip GPU/DRM dumps (keep FILTERED only)\n");
	}
}

/* ---- usermode helper state dump (best effort) ------------------------- */

static int r_run_state_helper(const char *tag)
{
	/* v15 (R-PROC2): the usermodehelper's file writes never landed (/cache,
	 * /metadata, /data/local/tmp all empty in TWRP) - most likely the UMH
	 * process runs with a different root / mount namespace.  So do NOT depend
	 * on files: dump everything straight to /dev/kmsg (kernel console ring),
	 * prefixed "R-PROC: ".  Try /proc/1/root/dev/kmsg as a fallback.
	 */
	static const char script[] =
		"T=\"$1\"; "
		"K=/dev/kmsg; [ -w $K ] || K=/proc/1/root/dev/kmsg; "
		"echo \"R-PROC: helper T=$T uptime=$(cut -d. -f1 /proc/uptime 2>/dev/null) pwd=$(pwd 2>&1)\" > $K 2>/dev/null; "
		"echo \"R-PROC: root=[$(ls / 2>&1 | tr '\\n' ' ')] data=[$(ls /data 2>&1 | head -3 | tr '\\n' ' ')] p1=[$(ls /proc/1/root 2>&1 | head -3 | tr '\\n' ' ')]\" > $K 2>/dev/null; "
		"echo \"R-PROC: BC=$(getprop sys.boot_completed 2>&1) MR=$(getprop init.svc.mi_ric_run 2>&1) load=$(cat /proc/loadavg 2>&1)\" > $K 2>/dev/null; "
		"echo \"R-PROC: dev=[$(ls -l /dev/tee* /dev/rpmb* /dev/mtee* /dev/mitee* 2>&1 | tr '\\n' ' ')]\" > $K 2>/dev/null; "
		"ps -A 2>/dev/null | grep -E 'mitee|mtee|MI_RIC' | while IFS= read -r l; do echo \"R-PROC: ps $l\" > $K 2>/dev/null; done; "
		"for p in /proc/[0-9]*; do c=$(cat $p/comm 2>/dev/null); case \"$c\" in *mitee*|*mtee*|MI_RIC) "
		"{ echo \"== $p $c\"; grep -E '^(State|voluntary_context|nonvoluntary)' $p/status 2>&1; echo -n 'syscall: '; cat $p/syscall 2>&1; echo -n 'wchan: '; cat $p/wchan 2>&1; echo; echo 'stack:'; cat $p/stack 2>&1; echo 'fds:'; ls -l $p/fd 2>&1 | head -40; for t in $p/task/*; do echo \"  th $(cat $t/comm 2>/dev/null): $(cat $t/syscall 2>&1)\"; done; } 2>&1 | while IFS= read -r l; do echo \"R-PROC: $l\" > $K 2>/dev/null; done; "
		";; esac; done; "
		"echo done > /dev/null";
	/* v12: these MUST be static: with UMH_NO_WAIT the kernel queues the exec and
	 * reads argv after this function returned - passing stack buffers caused a
	 * dangling-pointer Oops in __pi_strnlen/copy_string_kernel/kernel_execve
	 * (DUAL2an at 95.2s).  Also use UMH_WAIT_EXEC so exec has consumed them
	 * before we return.
	 */
	static char cmd[4096];
	static char *argv[6];
	static char *envp[] = { "HOME=/", "PATH=/system/bin:/system/xbin:/vendor/bin:/sbin", NULL };
	static char tagbuf[24];
	int rc;

	scnprintf(cmd, sizeof(cmd), "%s", script);
	scnprintf(tagbuf, sizeof(tagbuf), "%s", tag);
	argv[0] = "/system/bin/sh";
	argv[1] = "-c";
	argv[2] = cmd;
	argv[3] = "sh";
	argv[4] = tagbuf;
	argv[5] = NULL;
	rc = call_usermodehelper(argv[0], argv, envp, UMH_WAIT_EXEC);
	pr_info("R-ANDROID3: state helper tag=%s rc=%d\n", tag, rc);
	return rc;
}

/* ---- timer / ticks ---------------------------------------------------- */

static void r_diag_tick(struct work_struct *work)
{
	unsigned long up;

	if (r_timeout_done)
		return;
	if (diag) {
		char tag[24];

		up = r_up_s();
		scnprintf(tag, sizeof(tag), "t%lu", up);
		r_diag_snapshot(tag);
	}
	schedule_delayed_work(&r_diag_work, msecs_to_jiffies(diag_interval_ms));
}

static void r_state_tick(struct work_struct *work)
{
	unsigned long up;
	char tag[24];

	if (r_timeout_done)
		return;
	up = r_up_s();
	scnprintf(tag, sizeof(tag), "%lu", up);
	r_run_state_helper(tag);
	schedule_delayed_work(&r_state_work, msecs_to_jiffies(state_interval_ms));
}

/* ---- v7 (R-MIRIC1): delete /dev/block/by-name/gsort before MI_RIC starts ---
 *
 * MI_RIC (-r, launched by vendor mi_ric.rc on sys.boot_completed=1) opens
 * /dev/block/by-name/gsort, lseeks to 6MB and reads 79 bytes; on 6.6 that ends
 * in a kernel spin (99% kernel, RCU GP stuck, loadavg ~700).
 * If the by-name symlink is gone, MI_RIC's open fails -> "open ddr_gsort_partition
 * fail" -> mi_ric_run returns -1 -> process exits; no spin.
 *
 * ueventd creates the by-name links during early second stage, so poll once per
 * second for the first 120 s: while the link exists, run `rm -f` via usermode
 * helper (the same mechanism as the state helper, which works on this image).
 */
static void r_gsort_tick(struct work_struct *work)
{
	struct path p;
	int rc = 0, present;

	if (r_gsort_ticks >= 120)
		return;
	r_gsort_ticks++;
	present = (kern_path("/dev/block/by-name/gsort", 0, &p) == 0);
	if (present) {
		static char *argv[] = { "/system/bin/sh", "-c", "rm -f /dev/block/by-name/gsort", NULL };
		static char *envp[] = { "HOME=/", "PATH=/system/bin:/system/xbin:/vendor/bin:/sbin", NULL };

		path_put(&p);
		rc = call_usermodehelper(argv[0], argv, envp, UMH_NO_WAIT);
		if (!r_gsort_was_present)
			pr_emerg("R-ANDROID3: gsort link present (tick %d) -> rm helper rc=%d\n",
				 r_gsort_ticks, rc);
		r_gsort_was_present = true;
	} else if (r_gsort_was_present) {
		pr_emerg("R-ANDROID3: gsort link GONE (tick %d) -> MI_RIC open will fail fast\n",
			 r_gsort_ticks);
		r_gsort_was_present = false;
	}
	schedule_delayed_work(&r_gsort_work, msecs_to_jiffies(1000));
}

/* ---- v17 (R-TASK2): fd path + tee_ioctl_open_session_arg dump --------------
 * For the tasks spinning in ioctl(fd, TEE_IOC_OPEN_SESSION=0x8010a402, arg):
 *  - resolve fd -> path via task->files (to confirm /dev/tee0 vs other node)
 *  - access_process_vm() the first 64 bytes of the user argument
 *    (struct tee_ioctl_open_session_arg: uuid[16], clnt_uuid[16], clnt_login,
 *     cancel_id, session, ret, ret_origin, num_params)  -> which TA UUID spins.
 * Must be called OUTSIDE rcu_read_lock (access_process_vm can sleep).
 */
static void r_task_extra(struct task_struct *t)
{
	struct pt_regs *regs = task_pt_regs(t);
	struct file *f = NULL;
	unsigned long fd;
	char *pbuf;
	u8 b[64];
	int n;
	u32 login, cancel, session, ret, retorig, nparams;

	if (!regs || (int)regs->syscallno != 29)
		return;
	fd = regs->regs[0];
	if (t->files) {
		struct fdtable *fdt = files_fdtable(t->files);

		if ((int)fd >= 0 && (int)fd < (int)fdt->max_fds)
			f = fdt->fd[fd];
	}
	pbuf = kmalloc(256, GFP_KERNEL);
	if (pbuf) {
		if (f) {
			char *p = d_path(&f->f_path, pbuf, 256);

			if (!IS_ERR(p))
				pr_emerg("R-TASK: pid=%d comm=%s fd=%lu path=%s\n",
					 t->pid, t->comm, fd, p);
			else
				pr_emerg("R-TASK: pid=%d comm=%s fd=%lu path=<d_path err %ld>\n",
					 t->pid, t->comm, fd, PTR_ERR(p));
		} else {
			pr_emerg("R-TASK: pid=%d comm=%s fd=%lu path=<null file>\n",
				 t->pid, t->comm, fd);
		}
		kfree(pbuf);
	}
	if ((u32)regs->regs[1] != 0x8010a402u)
		return;
	n = access_process_vm(t, (unsigned long)regs->regs[2], b, sizeof(b), 0);
	if (n < 56) {
		pr_emerg("R-TASK: pid=%d comm=%s osarg access_process_vm n=%d\n",
			 t->pid, t->comm, n);
		return;
	}
	memcpy(&login, b + 32, 4);
	memcpy(&cancel, b + 36, 4);
	memcpy(&session, b + 40, 4);
	memcpy(&ret, b + 44, 4);
	memcpy(&retorig, b + 48, 4);
	memcpy(&nparams, b + 52, 4);
	pr_emerg("R-TASK: pid=%d comm=%s osarg uuid=%16phN clnt_uuid=%16phN login=0x%x cancel=0x%x session=%u ret=0x%x ret_origin=0x%x num_params=%u\n",
		 t->pid, t->comm, b, b + 16, login, cancel, session, ret, retorig, nparams);
}

/* ---- RDUMP (R-CMA18): kernel-timer task dump + early BCB ---- */
static int r_dump_ms = 92000;
module_param(r_dump_ms, int, 0644);
static struct timer_list r_dump_timers[NR_CPUS];
static atomic_t r_dump_fired = ATOMIC_INIT(0); /* R-ALLCPU */
static int r_bcb_done __maybe_unused;

static bool __maybe_unused r_is_android(void)
{
	struct task_struct *p, *g;
	bool found = false;

	rcu_read_lock();
	for_each_process_thread(g, p) {
		if (!strcmp(p->comm, "system_server") ||
		    !strcmp(p->comm, "zygote64") ||
		    !strcmp(p->comm, "zygote")) {
			found = true;
			break;
		}
	}
	rcu_read_unlock();
	return found;
}

static void __maybe_unused r_write_bcb(void)
{
	static const char * const paths[] = {
		"/dev/block/by-name/misc",
		"/dev/block/platform/bootdevice/by-name/misc",
		"/dev/block/platform/soc/1d84000.ufshc/by-name/misc",
	};
	char buf[288];
	struct file *f;
	loff_t pos;
	int i;

	for (i = 0; i < ARRAY_SIZE(paths); i++) {
		f = filp_open(paths[i], O_RDWR | O_SYNC, 0);
		if (IS_ERR(f)) {
			pr_emerg("RDUMP: bcb open %s err=%ld\n", paths[i], PTR_ERR(f));
			continue;
		}
		memset(buf, 0, sizeof(buf));
		strscpy(buf, "boot-fastboot", 32);
		pos = 0;
		pr_emerg("RDUMP: bcb write %s ret=%d\n", paths[i],
			 (int)kernel_write(f, buf, sizeof(buf), &pos));
		filp_close(f, NULL);
		return;
	}
	pr_emerg("RDUMP: bcb write FAILED\n");
}

static void __maybe_unused r_dump_one(void)
{
	struct task_struct *p, *g;
	int cnt = 0;

	rcu_read_lock();
	for_each_process_thread(g, p) {
		unsigned int st = READ_ONCE(p->__state);
		bool oncpu = READ_ONCE(p->on_cpu);

		if (!oncpu && st != TASK_UNINTERRUPTIBLE)
			continue;
		if (cnt >= 64)
			break;
		cnt++;
		pr_emerg("RDUMP: task pid=%d comm=%s state=0x%x on_cpu=%d\n",
			 p->pid, p->comm, st, (int)oncpu);
		sched_show_task(p);
	}
	rcu_read_unlock();
	pr_emerg("RDUMP: dump done cnt=%d\n", cnt);
}

extern void r_ptl_dump(void); /* kernel R-PTL light dump */

static void r_dump_timer_fn(struct timer_list *t)
{
	if (atomic_cmpxchg(&r_dump_fired, 0, 1) != 0) /* R-ALLCPU: only first firing cpu acts */
		return;
	pr_emerg("RDUMP: timer fired (cpu=%d)\n", raw_smp_processor_id());
	/* disp-port 2t37: no r_is_android skip (shutdown/timeout state should still dump) */
	r_ptl_dump();
	pr_emerg("RDUMP: timer dump complete, panicking\n");
	panic("RDUMP timer task dump");
}

/* R-WDT: MTK TOP_RGU hardware watchdog, petted by the same all-CPU hrtimers */
#define R_WDT_BASE 0x10007000UL
static void __iomem *r_wdt_base;
static unsigned long r_wdt_t0;

static void r_wdt_pet(void)
{
	if (r_wdt_base)
		writel(0x1971, r_wdt_base + 0x08); /* WDT_RST reload */
}

static irqreturn_t r_wdt_isr(int irq, void *dev)
{
	pr_emerg("R-WDT: pre-timeout IRQ (bark) cpu=%d\n", raw_smp_processor_id());
	/* R-2FI: reload WDT first -> fresh 30s window so the long dump+panic can finish (otherwise 2nd-stage reset hits mid-dump -> normal reboot, no fastboot) */
	if (r_wdt_base)
		writel(0x1971, r_wdt_base + 0x08);
	r_ptl_dump();
	pr_emerg("R-WDT: bark dump done, panicking\n");
	panic("R-WDT pre-timeout bark");
	return IRQ_HANDLED;
}

static void r_wdt_arm(int sec)
{
	u32 v;

	r_wdt_base = ioremap(R_WDT_BASE, 0x1000);
	if (!r_wdt_base) {
		pr_emerg("R-WDT: ioremap fail\n");
		return;
	}
	pr_emerg("R-WDT: pre mode=0x%x len=0x%x rst=0x%x\n",
		 readl(r_wdt_base), readl(r_wdt_base + 4), readl(r_wdt_base + 8));
	writel((u32)(((u32)sec << 6) << 5) | 0x8, r_wdt_base + 4); /* WDT_LENGTH: sec*2048 | KEY */
	writel(0x1971, r_wdt_base + 8);                            /* reload */
	v = readl(r_wdt_base);
	v &= ~((1u << 3) | (1u << 6)); /* clear IRQ_EN / DUAL_EN */
	v |= 0x1 | 0x4 | 0x8 | 0x40 | 0x22000000; /* R-WDT-IRQ: EN|EXRST_EN|IRQ_EN|DUAL_EN|KEY */
	writel(v, r_wdt_base);
	pr_emerg("R-WDT: armed %d s -> mode=0x%x len=0x%x\n", sec,
		 readl(r_wdt_base), readl(r_wdt_base + 4));
	{
		int irc = request_irq(465, r_wdt_isr, 0, "r_wdt", NULL);

		pr_emerg("R-WDT: request_irq(465) -> %d\n", irc);
	}
}

static struct hrtimer r_dump_hrt[NR_CPUS]; /* R-HRT: hardirq all-CPU dump timers */

static enum hrtimer_restart r_dump_hrt_fn(struct hrtimer *t)
{
	/* R-WDT: pet watchdog from same hrtimer source (periodic 8s); R-HANGFLAG: stop petting once hang detected */
	{ /* R-PTESEQ v2: progress gating with 60s grace after module init (avoid early-boot quiet window);
	     stop petting if r_hang_flag set, or (after grace) no pte progress >25s */
		extern int r_hang_flag;
		extern unsigned long r_pte_seq;
		static unsigned long last_seq;
		static unsigned long last_prog;

		if (r_pte_seq != last_seq) {
			last_seq = r_pte_seq;
			last_prog = jiffies;
		} else if (!last_prog) {
			last_prog = jiffies;
		}
		if (1) /* R-2FJ: WDT gating disabled (pet always, like 2fa/2fe) */
			r_wdt_pet();
	}
	{ /* R-HRTBEAT: per-CPU heartbeat (this hrtimer runs in hardirq on each CPU) */
		extern unsigned long r_hrt_last[];
		extern int r_hrt_cnt[];
		int hc = raw_smp_processor_id();

		if (hc < 64) {
			r_hrt_last[hc] = jiffies;
			r_hrt_cnt[hc]++;
		}
	}
	if (time_after_eq(jiffies, r_wdt_t0 + msecs_to_jiffies(r_dump_ms))) {
		if (atomic_cmpxchg(&r_dump_fired, 0, 1) == 0) {
			pr_emerg("RDUMP: hrtimer fired (cpu=%d)\n", raw_smp_processor_id());
			/* disp-port 2t37: no r_is_android skip */
			r_ptl_dump();
			pr_emerg("RDUMP: timer dump complete, panicking\n");
			panic("RDUMP timer task dump");
		}
		return HRTIMER_NORESTART;
	}
	hrtimer_forward_now(t, ktime_set(8, 0));
	return HRTIMER_RESTART;
}

static void r_start_hrt_one(void *arg)
{
	struct hrtimer *h = &r_dump_hrt[raw_smp_processor_id()];

	hrtimer_init(h, CLOCK_MONOTONIC, HRTIMER_MODE_REL_PINNED);
	h->function = r_dump_hrt_fn;
	hrtimer_start(h, ktime_set(8, 0), HRTIMER_MODE_REL_PINNED); /* R-WDT: periodic pet every 8s */
}

/* ---- v8 (R-MIRIC2): kill MI_RIC tasks ------------------------------------ */
static void r_miric_tick(struct work_struct *work)
{
	struct task_struct *p, *t;
	struct task_struct *saved[4];
	int nsaved = 0, si;
	int killed = 0, killed_fid = 0;
	int diag;
	unsigned long up;

	up = r_up_s();
	/* disp-port 2t22: early bcb write REMOVED (it wrote "boot-fastboot" to misc at up>=55,
	 * so every later reboot went to TWRP fastbootd). No bcb write at all now. */
	/* v16 (R-TASK1): state helper's usermodehelper cannot write /dev/kmsg nor
	 * files (different root/ns) -> dump the spinning task's syscall directly
	 * from kernel context (task_pt_regs): syscallno + x0..x3, state, times.
	 */
	diag = (!mitee_kill && task_diag &&
		(r_task_diag_last == 0 || up >= r_task_diag_last + 10));
	rcu_read_lock();
	for_each_process_thread(p, t) {
		if (strncmp(t->comm, "MI_RIC", 6) == 0) {
			send_sig(SIGKILL, p, 1);
			killed++;
		} else if (strstr(t->comm, "mitee") != NULL) {
			/* v11: all Xiaomi MiTEE HAL daemons (fidoca_mitee, mtd_mitee@1.2,
			 * mlipayd_mitee@1.1, tidad_mitee@1.1, vsimd_mitee, ...) spin in
			 * the kernel on 6.6 (RCU stall: CPU5 fidoca_mitee pid 3094;
			 * CPU6 mtd_mitee@1.2 pid 3047).  comm is only 15 chars.
			 * v13: if mitee_kill==0 leave them alive so the state helper can
			 * dump /proc/<pid>/{syscall,stack,fd} for diagnosis.
			 */
			if (mitee_kill) {
				send_sig(SIGKILL, p, 1);
				killed_fid++;
			} else if (diag) {
				struct pt_regs *regs = task_pt_regs(t);

				pr_emerg("R-TASK: pid=%d comm=%s state=0x%x utime=%llu stime=%llu syscall=%d x0=%llx x1=%llx x2=%llx x3=%llx x8=%llx\n",
					 t->pid, t->comm, (unsigned int)t->__state,
					 (unsigned long long)t->utime,
					 (unsigned long long)t->stime,
					 regs ? (int)regs->syscallno : -1,
					 regs ? (unsigned long long)regs->regs[0] : 0ULL,
					 regs ? (unsigned long long)regs->regs[1] : 0ULL,
					 regs ? (unsigned long long)regs->regs[2] : 0ULL,
					 regs ? (unsigned long long)regs->regs[3] : 0ULL,
					 regs ? (unsigned long long)regs->regs[8] : 0ULL);
				if (task_extra && nsaved < 4) {
					get_task_struct(t);
					saved[nsaved++] = t;
				}
			}
		}
	}
	rcu_read_unlock();
	if (diag) {
		for (si = 0; si < nsaved; si++) {
			r_task_extra(saved[si]);
			put_task_struct(saved[si]);
		}
		r_task_diag_last = up;
	}
	if (killed || killed_fid) {
		r_miric_kills += killed + killed_fid;
		pr_emerg("R-ANDROID3: killed MI_RIC=%d mitee=%d at uptime %lus (total %d)\n",
			 killed, killed_fid, up, r_miric_kills);
	}
	/* disp-port 2t46: re-arm the tick when mitee_kill is set too: 2t40 used
	 * mitee_kill=1 miric_kill=0 -> re-arm was gated on miric_kill only -> the
	 * tick ran once (before any mitee task existed) and never killed anything. */
	if (miric_kill || mitee_kill)
		schedule_delayed_work(&r_miric_work, msecs_to_jiffies(1000));
}

/* ---- v18: R-TASK summary printed at timeout tail ------------------------- */
static void r_task_summary(void)
{
	struct task_struct *p, *t;
	int n = 0;

	rcu_read_lock();
	for_each_process_thread(p, t) {
		struct pt_regs *regs;

		if (strstr(t->comm, "mitee") == NULL &&
		    strncmp(t->comm, "MI_RIC", 6) != 0)
			continue;
		regs = task_pt_regs(t);
		pr_emerg("R-TASK-END: pid=%d comm=%s state=0x%x utime=%llu stime=%llu syscall=%d x0=%llx x1=%llx x2=%llx x3=%llx x8=%llx\n",
			 t->pid, t->comm, (unsigned int)t->__state,
			 (unsigned long long)t->utime, (unsigned long long)t->stime,
			 regs ? (int)regs->syscallno : -1,
			 regs ? (unsigned long long)regs->regs[0] : 0ULL,
			 regs ? (unsigned long long)regs->regs[1] : 0ULL,
			 regs ? (unsigned long long)regs->regs[2] : 0ULL,
			 regs ? (unsigned long long)regs->regs[3] : 0ULL,
			 regs ? (unsigned long long)regs->regs[8] : 0ULL);
		n++;
	}
	rcu_read_unlock();
	pr_emerg("R-TASK-END: total %d tasks\n", n);
}

static void r_android_timeout(struct work_struct *work)
{
	char *sum;
	bool has[16];
	bool booted __maybe_unused = false;

	if (r_timeout_done)
		return;
	r_timeout_done = true;

	sum = kmalloc(6000, GFP_KERNEL);
	if (sum) {
		r_proc_summary(sum, 5200, has);
		booted = has[2]; /* system_server alive -> boot completed */
		scnprintf(sum + strlen(sum), 600,
			"\nR-ANDROID3: TIMEOUT %d ms: init=%d zygote=%d system_server=%d servicemanager=%d logd=%d vold=%d adbd=%d keystore2=%d hwservicemanager=%d tee-supplicant=%d keymaster_comm=%d gatekeeper=%d apexd=%d netd=%d statsd=%d\n",
			timeout_ms, has[0], has[1], has[2], has[3], has[4], has[5], has[6],
			has[7], has[8], has[9], has[10], has[11], has[12], has[13], has[14]);
		pr_emerg("R-ANDROID3: TIMEOUT %d ms: init=%d zygote=%d system_server=%d servicemanager=%d logd=%d vold=%d adbd=%d keystore2=%d hwservicemanager=%d tee-supplicant=%d keymaster_comm=%d gatekeeper=%d apexd=%d netd=%d statsd=%d\n",
			timeout_ms, has[0], has[1], has[2], has[3], has[4], has[5], has[6],
			has[7], has[8], has[9], has[10], has[11], has[12], has[13], has[14]);
		pr_emerg("R-ANDROID3: procs: %s\n", sum);
		kfree(sum);
	}

	/* final kmsg delta (retry a few times in case target is briefly not ready) */
	if (diag) {
		int i;

		for (i = 0; i < 5; i++) {
			if (r_diag_snapshot("timeout"))
				break;
			msleep(200);
		}
	}

	/* keyword-filtered copy of the whole ring to console (independent of files) */
	r_dump_filtered_console();

	/* disp-port 2t37: v19 booted-skip RESTORED (with the 3 fixes: no early-bcb,
	 * RDUMP no skip, no blocking file write before panic). If system_server is
	 * alive -> boot completed -> do not dump/panic. */
	if (booted) {
		pr_emerg("R-ANDROID3: v19 system_server present -> boot completed, skip timeout state/panic\n");
		return;
	}

	/* best-effort state dump (logcat / getprop / ps) */
	{
		char tag[24];

		scnprintf(tag, sizeof(tag), "timeout%lu", r_up_s());
		if (state_helper)
			r_run_state_helper(tag);
	}

	/* v18: re-print the R-TASK summary at the very end (after all dumps) so it
	 * is at the tail of the console ring even if something floods it.
	 */
	if (!mitee_kill && task_diag)
		r_task_summary();

	msleep(post_delay_ms);

	/* disp-port 2t37: no blocking file write before panic (in shutdown state
	 * r_diag_append could block on stopped fs/UFS and panic would never run). */
	panic("R-ANDROID3 boot timeout");
}

/* ===== R-2FH: UMH property experiments (root, workqueue context, 1s cadence) ===== */
static int r_umh_n;
static void r_umh_work_fn(struct work_struct *work);
static DECLARE_DELAYED_WORK(r_umh_work, r_umh_work_fn);

static void r_umh_work_fn(struct work_struct *work)
{
	static char *argv[] = { "/system/bin/sh", "-c",
		"setprop dalvik.vm.usejit false; "
		"setprop persist.device_config.mglru_native.lru_gen_config none; "
		"setprop service.bootanim.exit 0; "
		"echo 0 > /sys/kernel/mm/lru_gen/enabled; "
		"setprop r.umh.seen 1; "
		"echo \"R-UMH-PROPS usejit=$(getprop dalvik.vm.usejit) lrugen=$(cat /sys/kernel/mm/lru_gen/enabled 2>/dev/null) bootexit=$(getprop service.bootanim.exit) mglru=$(getprop persist.device_config.mglru_native.lru_gen_config) seen=$(date +%s)\" > /dev/kmsg; "
		"echo \"R-2FI umh uptime=$(cut -d' ' -f1 /proc/uptime) usejit=$(getprop dalvik.vm.usejit) lrugen=$(cat /sys/kernel/mm/lru_gen/enabled 2>/dev/null) bootexit=$(getprop service.bootanim.exit) seen=$(getprop r.umh.seen) id=$(id)\" > /data/local/tmp/r_umh.txt 2>/dev/null", NULL };
	static char *envp[] = { "HOME=/", "PATH=/system/bin:/system/xbin:/vendor/bin:/sbin", NULL };
	int rc;

	rc = call_usermodehelper(argv[0], argv, envp, UMH_WAIT_EXEC);
	if (r_umh_n < 5 || (r_umh_n % 10) == 0)
		pr_emerg("R-UMH: n=%d rc=%d\n", r_umh_n, rc);
	r_umh_n++;
	if (r_umh_n < 300)
		schedule_delayed_work(&r_umh_work, msecs_to_jiffies(1000));
}

/* disp-port 2t27: 2t20 base + only early-bcb removal; RDUMP skip/timeout append/WDT restored */
static int __init r_android_timer_init(void)
{
	pr_emerg("R-ANDROID3: boottimer armed timeout_ms=%d diag=%d diag_interval_ms=%d state_interval_ms=%d dump_filtered=%d\n",
		 timeout_ms, diag, diag_interval_ms, state_interval_ms, dump_filtered);
	if (diag) {
		r_kbuf = vmalloc(R_KBUF_SZ);
		if (!r_kbuf)
			pr_warn("R-ANDROID3: vmalloc diag buffer failed, diag disabled\n");
	}
	INIT_DELAYED_WORK(&r_android_timer, r_android_timeout);
	INIT_DELAYED_WORK(&r_diag_work, r_diag_tick);
	INIT_DELAYED_WORK(&r_state_work, r_state_tick);
	INIT_DELAYED_WORK(&r_gsort_work, r_gsort_tick);
	INIT_DELAYED_WORK(&r_miric_work, r_miric_tick);
	if (timeout_ms > 0)
		schedule_delayed_work_on(0, &r_android_timer, msecs_to_jiffies(timeout_ms)); /* R-TIMERCPU0 */
	if (diag && r_kbuf)
		schedule_delayed_work(&r_diag_work, msecs_to_jiffies(3000));
	if (diag && r_kbuf && state_interval_ms > 0)
		schedule_delayed_work(&r_state_work, msecs_to_jiffies(state_interval_ms));
	if (gsort_rm)
		schedule_delayed_work(&r_gsort_work, msecs_to_jiffies(1000));
	if (miric_kill)
		schedule_delayed_work(&r_miric_work, msecs_to_jiffies(2000));
	{ /* R-ALLCPU: arm on every CPU */
		int i, ncpu = nr_cpu_ids;

		if (ncpu > NR_CPUS)
			ncpu = NR_CPUS;
		for (i = 0; i < ncpu; i++) {
			timer_setup(&r_dump_timers[i], r_dump_timer_fn, 0);
			r_dump_timers[i].expires = jiffies + msecs_to_jiffies(r_dump_ms);
			add_timer_on(&r_dump_timers[i], i);
		}
		pr_emerg("RDUMP: kernel timers armed on %d cpus, %d ms\n", ncpu, r_dump_ms);
	}
	r_wdt_t0 = jiffies;
	r_wdt_arm(30); /* R-WDT: 30s HW watchdog; petted every 8s by hrtimers */
	{ /* R-HRT: arm hrtimers on every online CPU (hardirq context) */
		int hi;
		for_each_online_cpu(hi)
			smp_call_function_single(hi, r_start_hrt_one, NULL, 1);
		pr_emerg("RDUMP: hrtimers armed on all online cpus, %d ms\n", r_dump_ms);
	}
	pr_emerg("RDUMP: kernel timer armed %d ms\n", r_dump_ms);
	{ /* R-2FH: UMH prop experiments */
		schedule_delayed_work(&r_umh_work, msecs_to_jiffies(5000));
		pr_emerg("R-UMH: armed (start 5s, period 1s, max 300)\n");
	}
	return 0;
}

static void __exit r_android_timer_exit(void)
{
	cancel_delayed_work_sync(&r_android_timer);
	cancel_delayed_work_sync(&r_diag_work);
	cancel_delayed_work_sync(&r_state_work);
	cancel_delayed_work_sync(&r_gsort_work);
	cancel_delayed_work_sync(&r_miric_work);
	cancel_delayed_work_sync(&r_umh_work);
	if (r_kbuf) {
		vfree(r_kbuf);
		r_kbuf = NULL;
	}
}

module_init(r_android_timer_init);
module_exit(r_android_timer_exit);

MODULE_AUTHOR("android bring-up");
MODULE_DESCRIPTION("R-ANDROID3 boot timer + persistent diagnostics");
MODULE_LICENSE("GPL");
