// SPDX-License-Identifier: GPL-2.0
/*
 * Redmi K40 Gaming (ares) PMIC power key — 6.6 legacy-DT adapter (SOC-IO PK1).
 *
 * The 4.14 DT describes the MT6359 PMIC as:
 *   mt6359-pmic (interrupt-controller) -> mt-pmic {
 *       compatible = "mediatek,mt-pmic";
 *       interrupts = <0x30 0x04 0x32 0x04 0x31 0x04 0x33 0x04 ...>;
 *       interrupt-names = "pwrkey", "pwrkey_r", "homekey", "homekey_r", ...;
 *   };
 * The 6.6 device-modules mt6397 MFD (mt6397.ko) has legacy MT6359 support:
 * it binds mt6359-pmic, installs the mt6358 irq domain and registers a
 * platform device named "mt-pmic" for that child node.  The mainline
 * mtk-pmic-keys driver only matches "mediatek,mt6359p-keys" nodes with
 * linux,keycodes children, so it cannot bind here.
 *
 * This module is a platform driver whose *name* is "mt-pmic": the platform
 * bus falls back to pdev->name == drv->name when the driver has no
 * of_match_table, so it binds to the legacy "mt-pmic" mfd cell created by
 * mt6397.ko (no changes to mt6397-core.c or mtk-pmic-keys.c needed).
 *
 * Register setup copied from mtk-pmic-keys.c mt6359p_regs:
 *   PWRKEY interrupt enable = MT6359P_PSC_TOP_INT_CON0 (0x910) bit 0 (0x1)
 *   press irq = platform_get_irq(pdev, 0)   -> hwirq 0x30 PWRKEY
 *   release irq = platform_get_irq(pdev, 1) -> hwirq 0x32 PWRKEY_R
 *   release_irq=true -> press handler reports 1, release handler reports 0
 * We deliberately do NOT touch TOP_RST_MISC / long-press-reset settings.
 */
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/platform_device.h>
#include <linux/regmap.h>
#include <linux/input.h>
#include <linux/interrupt.h>
#include <linux/of.h>
#include <linux/of_irq.h>
#include <linux/pm_wakeup.h>
#include <linux/mfd/mt6397/core.h>

/*
 * MT6359P_PSC_TOP_INT_CON0 = 0x910 (kernel_device_modules-6.6/include/
 * linux/mfd/mt6359p/registers.h:81).  Defined locally because the 6.6
 * kernel-6.6 include path shadows that header with a different copy.
 */
#define PK_INT_CON0	0x910
#define PK_INT_PWRKEY	0x1

struct ares_pwrkey {
	struct device *dev;
	struct regmap *regmap;
	struct input_dev *input;
	int irq_press;
	int irq_release;
};

static struct ares_pwrkey *g_pk;

static irqreturn_t pk_press_thread(int irq, void *data)
{
	struct ares_pwrkey *pk = data;

	input_report_key(pk->input, KEY_POWER, 1);
	input_sync(pk->input);
	pr_info("ares_pwrkey: KEY_POWER pressed (KEY_POWER=116, irq=%d)\n", irq);
	return IRQ_HANDLED;
}

static irqreturn_t pk_release_thread(int irq, void *data)
{
	struct ares_pwrkey *pk = data;

	input_report_key(pk->input, KEY_POWER, 0);
	input_sync(pk->input);
	pr_info("ares_pwrkey: KEY_POWER released (KEY_POWER=116, irq=%d)\n", irq);
	return IRQ_HANDLED;
}

static int pk_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct device_node *np = dev->of_node;
	struct mt6397_chip *chip;
	struct ares_pwrkey *pk;
	struct input_dev *input;
	struct regmap *regmap;
	int irq_p, irq_r, ret;

	pr_info("ares_pwrkey: probe start (pdev=%s of_node=%pOF)\n", pdev->name, np);

	regmap = dev_get_regmap(dev->parent, NULL);
	if (!regmap) {
		chip = dev_get_drvdata(dev->parent);
		if (chip && chip->regmap)
			regmap = chip->regmap;
	}
	if (!regmap) {
		dev_err(dev, "ares_pwrkey: no parent regmap (parent=%s)\n",
			dev_name(dev->parent));
		return -ENODEV;
	}
	pr_info("ares_pwrkey: regmap=%px parent=%s\n", regmap, dev_name(dev->parent));

	pk = devm_kzalloc(dev, sizeof(*pk), GFP_KERNEL);
	if (!pk)
		return -ENOMEM;
	pk->dev = dev;
	pk->regmap = regmap;

	input = devm_input_allocate_device(dev);
	if (!input)
		return -ENOMEM;
	input->name = "mtk-pmic-keys";
	input->id.bustype = BUS_HOST;
	input->id.vendor = 0x0001;
	input->id.product = 0x0001;
	input->id.version = 0x0001;
	input->dev.parent = dev;
	input_set_capability(input, EV_KEY, KEY_POWER);
	pk->input = input;

	irq_p = platform_get_irq(pdev, 0);
	if (irq_p < 0) {
		dev_err(dev, "ares_pwrkey: platform_get_irq(0) failed %d\n", irq_p);
		return irq_p;
	}
	irq_r = platform_get_irq(pdev, 1);
	pr_info("ares_pwrkey: irq_press=%d irq_release=%d\n", irq_p, irq_r);

	ret = regmap_update_bits(regmap, PK_INT_CON0, PK_INT_PWRKEY, PK_INT_PWRKEY);
	pr_info("ares_pwrkey: enable pwrkey irq bit (reg 0x%x mask 0x%x) rc=%d\n",
		PK_INT_CON0, PK_INT_PWRKEY, ret);
	if (ret) {
		dev_err(dev, "ares_pwrkey: regmap_update_bits failed %d\n", ret);
		return ret;
	}

	ret = devm_request_threaded_irq(dev, irq_p, NULL, pk_press_thread,
					IRQF_ONESHOT | IRQF_TRIGGER_HIGH,
					"pk-pwrkey", pk);
	if (ret) {
		dev_err(dev, "ares_pwrkey: request irq_press %d failed %d\n", irq_p, ret);
		return ret;
	}
	if (irq_r > 0) {
		ret = devm_request_threaded_irq(dev, irq_r, NULL, pk_release_thread,
						IRQF_ONESHOT | IRQF_TRIGGER_HIGH,
						"pk-pwrkey-r", pk);
		if (ret)
			dev_err(dev, "ares_pwrkey: request irq_release %d failed %d (release irq disabled)\n",
				irq_r, ret);
	}

	ret = input_register_device(input);
	if (ret) {
		dev_err(dev, "ares_pwrkey: input_register_device failed %d\n", ret);
		return ret;
	}
	platform_set_drvdata(pdev, pk);
	g_pk = pk;
	pr_info("ares_pwrkey: probe ok (input='mtk-pmic-keys', press irq=%d, release irq=%d)\n",
		irq_p, irq_r);
	return 0;
}

static int pk_remove(struct platform_device *pdev)
{
	g_pk = NULL;
	return 0;
}

static struct platform_driver pk_driver = {
	.probe = pk_probe,
	.remove = pk_remove,
	.driver = {
		.name = "mt-pmic",	/* binds mfd cell "mt-pmic" (no of_match_table) */
	},
};
module_platform_driver(pk_driver);

MODULE_DESCRIPTION("ares PMIC power key over mt6397 legacy mt-pmic node");
MODULE_LICENSE("GPL");
