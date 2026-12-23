// SPDX-License-Identifier: GPL-2.0
/* r_kglog: bring-up diagnostics
 *  - /proc/rkglog (0444): kernel log ring (may be blocked by SELinux for shell)
 *  - timed filtered dump to CONSOLE (pr_emerg) at several offsets so it survives in
 *    console-ramoops (256KB) and can be read after reboot: keywords mali/kbase/gpufreq/...
 *  - try to set /proc/sys/kernel/dmesg_restrict=0 via kernel_write
 */
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/proc_fs.h>
#include <linux/uaccess.h>
#include <linux/vmalloc.h>
#include <linux/kmsg_dump.h>
#include <linux/fs.h>
#include <linux/workqueue.h>
#include <linux/string.h>
#include <linux/delay.h>

#define RKG_BUF_SIZE (4 * 1024 * 1024)
#define RKG_MAX_PRINT_LINES 500

static char *rkg_buf;
static size_t rkg_len;
static DEFINE_MUTEX(rkg_lock);
static struct proc_dir_entry *rkg_entry;
static struct delayed_work rkg_dw;
static int rkg_idx;

static const unsigned int rkg_offsets_ms[] = { 45000, 75000, 120000, 180000, 240000, 270000, 288000 };

static void rkg_collect(void)
{
	struct kmsg_dump_iter iter = {};
	char line[1024];
	size_t len;

	if (!rkg_buf)
		rkg_buf = vmalloc(RKG_BUF_SIZE);
	if (!rkg_buf)
		return;
	rkg_len = 0;
	kmsg_dump_rewind(&iter);
	while (kmsg_dump_get_line(&iter, true, line, sizeof(line), &len)) {
		if (rkg_len + len + 1 >= RKG_BUF_SIZE)
			break;
		memcpy(rkg_buf + rkg_len, line, len);
		rkg_len += len;
	}
	rkg_buf[rkg_len] = 0;
}

static const char * const rkg_keys[] = {
	"mali", "kbase", "gpufreq", "GPU/FREQ", "valhall", "WA blob", "firmware",
	"Probed", "GPU identified", "Kernel DDK", "devfreq", "sspm", "R-GPU",
	"tolerated", "bandwith", "bandwidth", "ged:", "ged_", "ged ",
};

static const char *rkg_ci_strstr(const char *hay, const char *needle)
{
	size_t nl = strlen(needle);
	const char *p;

	if (!nl)
		return hay;
	for (p = hay; *p; p++) {
		size_t i;
		for (i = 0; i < nl; i++) {
			char a = p[i], b = needle[i];
			if (!a)
				return NULL;
			if (a >= 'A' && a <= 'Z') a += 'a' - 'A';
			if (b >= 'A' && b <= 'Z') b += 'a' - 'A';
			if (a != b)
				break;
		}
		if (i == nl)
			return p;
	}
	return NULL;
}

static bool rkg_match(const char *line)
{
	unsigned int i;

	for (i = 0; i < ARRAY_SIZE(rkg_keys); i++)
		if (rkg_ci_strstr(line, rkg_keys[i]))
			return true;
	return false;
}

static void rkg_dump_filtered(void)
{
	char *p, *nl;
	unsigned int printed = 0;

	mutex_lock(&rkg_lock);
	rkg_collect();
	if (rkg_len) {
		pr_emerg("R-KGLOG-BEGIN idx=%d len=%zu\n", rkg_idx, rkg_len);
		p = rkg_buf;
		while (p < rkg_buf + rkg_len && printed < RKG_MAX_PRINT_LINES) {
			nl = strchr(p, '\n');
			if (!nl)
				break;
			*nl = 0;
			if (rkg_match(p)) {
				pr_emerg("R-KGLOG: %s\n", p);
				printed++;
			}
			p = nl + 1;
		}
		pr_emerg("R-KGLOG-END idx=%d lines=%u\n", rkg_idx, printed);
	}
	mutex_unlock(&rkg_lock);
}

static void rkg_workfn(struct work_struct *w)
{
	rkg_dump_filtered();
	rkg_idx++;
	if (rkg_idx < ARRAY_SIZE(rkg_offsets_ms))
		schedule_delayed_work(&rkg_dw,
			msecs_to_jiffies(rkg_offsets_ms[rkg_idx] - rkg_offsets_ms[rkg_idx - 1]));
}

static ssize_t rkg_read(struct file *f, char __user *ubuf, size_t count, loff_t *ppos)
{
	ssize_t ret = 0;

	mutex_lock(&rkg_lock);
	if (*ppos == 0)
		rkg_collect();
	if (*ppos < rkg_len) {
		size_t n = min(count, rkg_len - (size_t)*ppos);
		if (copy_to_user(ubuf, rkg_buf + *ppos, n))
			ret = -EFAULT;
		else {
			*ppos += n;
			ret = n;
		}
	}
	mutex_unlock(&rkg_lock);
	return ret;
}

static const struct proc_ops rkg_pops = {
	.proc_read = rkg_read,
	.proc_lseek = default_llseek,
};

static void rkg_relax_dmesg(void)
{
	struct file *f;
	loff_t pos = 0;
	ssize_t n;

	f = filp_open("/proc/sys/kernel/dmesg_restrict", O_WRONLY, 0);
	if (IS_ERR(f)) {
		pr_info("r_kglog: open dmesg_restrict failed (%ld)\n", PTR_ERR(f));
		return;
	}
	n = kernel_write(f, "0\n", 2, &pos);
	filp_close(f, NULL);
	pr_info("r_kglog: dmesg_restrict write rc=%zd\n", n);
}

MODULE_IMPORT_NS(VFS_internal_I_am_really_a_filesystem_and_am_NOT_a_driver);

static int __init r_kglog_init(void)
{
	rkg_entry = proc_create("rkglog", 0444, NULL, &rkg_pops);
	pr_info("r_kglog: init (proc=%s, 4M ring, timed console dumps)\n",
		rkg_entry ? "ok" : "FAIL");
	rkg_relax_dmesg();
	INIT_DELAYED_WORK(&rkg_dw, rkg_workfn);
	rkg_idx = 0;
	schedule_delayed_work(&rkg_dw, msecs_to_jiffies(rkg_offsets_ms[0]));
	return 0;
}

static void __exit r_kglog_exit(void)
{
	cancel_delayed_work_sync(&rkg_dw);
	if (rkg_entry)
		proc_remove(rkg_entry);
	if (rkg_buf)
		vfree(rkg_buf);
}

module_init(r_kglog_init);
module_exit(r_kglog_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("kernel log ring + timed filtered console dump (bring-up diag)");
