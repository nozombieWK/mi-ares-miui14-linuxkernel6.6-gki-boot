// SPDX-License-Identifier: GPL-2.0
/*
 * aee_hangdet stub (R-DISP5).
 *
 * The staging aee_hangdet.ko panics on this 6.6 kernel / ares DT:
 *   aee_reboot_hook_init() -> reboot_set_flag(true) -> ioread32(toprgu_base+0x24)
 * with toprgu_base == NULL (no "mediatek,mt6589-wdt" node in the stock 4.14 DT;
 * the rest of the driver guards toprgu_base, these two helpers do not).
 * Rebuilding the real driver needs MTK_SIP_KERNEL_RGU_CONTROL (missing in the
 * 6.6 mtk_sip_svc.h), and hangdet is not needed for display bring-up.  This
 * stub keeps the single exported symbol (kwdt_regist_irq_info, imported by
 * irq_monitor) with the identical prototype so the symbol CRC matches.
 */
#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/init.h>

static void (*kwdt_irq_fn)(void);

void kwdt_regist_irq_info(void (*fn)(void))
{
	kwdt_irq_fn = fn;
}
EXPORT_SYMBOL_GPL(kwdt_regist_irq_info);

static int __init stub_aee_hangdet_init(void)
{
	pr_info("aee_hangdet: R-DISP5 no-op stub loaded (original crashy module skipped)\n");
	return 0;
}

static void __exit stub_aee_hangdet_exit(void)
{
}

module_init(stub_aee_hangdet_init);
module_exit(stub_aee_hangdet_exit);

MODULE_AUTHOR("disp-port R-DISP5 stub");
MODULE_DESCRIPTION("aee_hangdet no-op stub (kwdt_regist_irq_info only) for 6.6 ares bringup");
MODULE_LICENSE("GPL");
