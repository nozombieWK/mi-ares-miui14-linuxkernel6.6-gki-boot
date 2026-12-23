// SPDX-License-Identifier: GPL-2.0
/*
 * R-CHG1 (2026-12-18): "primary_chg" presence guard / stub for MT6893 ares 6.6 TWRP.
 *
 * Order of insmod:
 *   charger_class -> ares_battery_psy -> mt6360-core -> mt6360-adc ->
 *   mt6360_pmu_chg -> ares_primary_chg -> tcpc_mt6360 -> ... -> tcpci_late_sync
 *
 * If the real MT6360 charger driver (mt6360_pmu_chg, compatible
 * "mediatek,mt6360-chg", chg_name "primary_chg") came up, this module does
 * nothing: get_charger_by_name("primary_chg") succeeds and water detection
 * talks to the real MT6360 charger ops.
 *
 * If the real driver did NOT register (e.g. MFD/IIO probe failed), this
 * module registers a STUB charger_device named "primary_chg" with ops == NULL
 * so that tcpc_mt6360's mt6360_i2c_probe() no longer hits the R248-tolerated
 * "get charger device fail" branch.  All charger_dev_* wrappers in
 * charger_class.ko check ops for NULL and return -EOPNOTSUPP, so the water
 * detection code paths degrade gracefully instead of crashing.
 *
 * The log line "R-CHG1: primary_chg STUB" tells which case happened; look for
 * it (or its absence) in dmesg.
 */
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/err.h>
#include <linux/platform_device.h>
#include <linux/power_supply.h>

#include "charger_class.h"

static struct platform_device *ares_pchg_pdev;
static struct charger_device *ares_pchg_dev;

static int __init ares_pchg_init(void)
{
	struct charger_device *real;

	real = get_charger_by_name("primary_chg");
	if (real) {
		pr_info("R-CHG1: primary_chg already registered (real charger driver) - guard idle\n");
		return 0;
	}

	pr_warn("R-CHG1: primary_chg NOT found -> register STUB charger_device (ops NULL, water detection calls return -EOPNOTSUPP)\n");

	ares_pchg_pdev = platform_device_register_simple("ares_primary_chg", -1,
							 NULL, 0);
	if (IS_ERR(ares_pchg_pdev)) {
		pr_err("R-CHG1: platform_device_register_simple fail %ld\n",
		       PTR_ERR(ares_pchg_pdev));
		return PTR_ERR(ares_pchg_pdev);
	}

	ares_pchg_dev = charger_device_register("primary_chg",
						&ares_pchg_pdev->dev,
						NULL, NULL, NULL);
	if (IS_ERR(ares_pchg_dev)) {
		pr_err("R-CHG1: stub charger_device_register fail %ld\n",
		       PTR_ERR(ares_pchg_dev));
		platform_device_unregister(ares_pchg_pdev);
		ares_pchg_pdev = NULL;
		return PTR_ERR(ares_pchg_dev);
	}
	pr_info("R-CHG1: primary_chg STUB registered (charger_class lookup will succeed)\n");
	return 0;
}

static void __exit ares_pchg_exit(void)
{
	if (!IS_ERR_OR_NULL(ares_pchg_dev)) {
		charger_device_unregister(ares_pchg_dev);
		ares_pchg_dev = NULL;
	}
	if (!IS_ERR_OR_NULL(ares_pchg_pdev)) {
		platform_device_unregister(ares_pchg_pdev);
		ares_pchg_pdev = NULL;
	}
}

module_init(ares_pchg_init);
module_exit(ares_pchg_exit);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("R-CHG1 primary_chg presence guard / stub (MT6893 ares 6.6 TWRP)");
MODULE_AUTHOR("charger subagent");
