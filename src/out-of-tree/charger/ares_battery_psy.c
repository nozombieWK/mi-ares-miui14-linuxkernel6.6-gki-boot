// SPDX-License-Identifier: GPL-2.0
/*
 * R-CHG1 v4 (2026-12-18): "battery" power_supply bridge for MT6893/ares 6.6 TWRP.
 *
 * v3 read the MT6360 PMU ADC (VBAT/IBAT/TEMP) through charger_class and set
 * status from CHG_EN only.  User report on FINAL6: after unplugging USB the
 * TWRP battery icon kept the "+" (charging) sign, because CHG_EN stays set
 * even without VBUS and the charger driver's pwr_rdy handler only logs.
 *
 * v4: status/online follow the real VBUS:
 *   online = (vbus_adc >= 3500000 uV)          [ADC_CHANNEL_VBUS, mt6360 VBUSDIV5]
 *   status = CHARGING  iff online && CHG_EN
 *          = NOT_CHARGING otherwise
 * plus a 2 s monitor work that logs state transitions and calls
 * power_supply_changed() so TWRP/tcpc see plug/unplug without polling lag:
 *   "R-CHG1: batt update: online=.. status=.. soc=.. vbat=.. ibat=.. temp=.."
 *
 * voltage_now / current_now / temp still come from the MT6360 ADC; capacity is
 * a crude OCV lookup on VBAT (not a real fuel gauge).  If the charger is
 * missing or ADC reads fail, falls back to the old static bridge values
 * (soc 50%, 3.9 V, 25 C, NOT_CHARGING).
 *
 * Depends on charger_class only; loaded after charger_class.
 */
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/platform_device.h>
#include <linux/power_supply.h>
#include <linux/jiffies.h>
#include <linux/workqueue.h>

#include "charger_class.h"

#define ARES_BAT_DRVNAME "ares_battery_psy"
#define ARES_ADC_REFRESH_MS 300
#define ARES_MON_INTERVAL_MS 2000
#define ARES_VBUS_PRESENT_UV 3500000	/* 3.5 V */
#define ARES_VBUS_MAX_UV 20000000

struct ares_bat_cache {
	bool inited;
	unsigned long last;
	bool v_valid, i_valid, t_valid, en_valid, vbus_valid;
	int uv, ua, temp10, vbus_uv;
	bool enabled;
};
static struct ares_bat_cache ares_bat;

struct ares_bat_last {
	bool inited;
	int online, status, soc, uv, ua, temp10;
};
static struct ares_bat_last ares_last;

static struct charger_device *ares_chg;
static struct power_supply *ares_psy;
static struct delayed_work ares_bat_mon_work_struct;
static bool ares_mon_started;

static struct charger_device *ares_get_chg(void)
{
	if (ares_chg)
		return ares_chg;
	/* class_find_device() takes a reference; hold it for module lifetime */
	ares_chg = get_charger_by_name("primary_chg");
	return ares_chg;
}

/* crude Li-ion OCV -> SOC lookup (VBAT in uV). Approximate only. */
static int ares_vbat_to_soc(int uv)
{
	static const int tbl[][2] = {
		{4400000, 100}, {4300000, 96}, {4200000, 88}, {4100000, 78},
		{4000000, 66},  {3900000, 52}, {3800000, 38}, {3700000, 25},
		{3600000, 14},  {3500000, 7},  {3400000, 3},  {3300000, 1},
	};
	int i, n = ARRAY_SIZE(tbl);

	if (uv >= tbl[0][0])
		return tbl[0][1];
	if (uv <= tbl[n - 1][0])
		return tbl[n - 1][1];
	for (i = 0; i < n - 1; i++) {
		if (uv <= tbl[i][0] && uv >= tbl[i + 1][0]) {
			int dv = tbl[i][0] - tbl[i + 1][0];
			int ds = tbl[i][1] - tbl[i + 1][1];
			int x = uv - tbl[i + 1][0];

			return tbl[i + 1][1] + (x * ds + dv / 2) / dv;
		}
	}
	return 50;
}

static void ares_refresh(void)
{
	struct charger_device *chg;
	int v = 0, m = 0, t = 0;
	unsigned long now = jiffies;

	if (ares_bat.inited &&
	    time_before(now, ares_bat.last + msecs_to_jiffies(ARES_ADC_REFRESH_MS)))
		return;

	ares_bat.last = now;
	ares_bat.inited = true;
	ares_bat.v_valid = ares_bat.i_valid = ares_bat.t_valid = false;
	ares_bat.en_valid = false;
	ares_bat.vbus_valid = false;

	chg = ares_get_chg();
	if (!chg)
		return;

	if (charger_dev_get_adc(chg, ADC_CHANNEL_VBAT, &v, &m) == 0 &&
	    v >= 2500000 && v <= 5000000) {
		ares_bat.uv = v;
		ares_bat.v_valid = true;
	}
	if (charger_dev_get_adc(chg, ADC_CHANNEL_IBAT, &v, &m) == 0 &&
	    v > -20000000 && v < 20000000) {
		ares_bat.ua = v;
		ares_bat.i_valid = true;
	}
	if (charger_dev_get_temperature(chg, &t, &m) == 0 && t >= -20 && t <= 100) {
		ares_bat.temp10 = t * 10;
		ares_bat.t_valid = true;
	}
	if (charger_dev_is_enabled(chg, &ares_bat.enabled) == 0)
		ares_bat.en_valid = true;
	/* VBUS: ADC_CHANNEL_VBUS -> MT6360 VBUSDIV5, processed in uV */
	if (charger_dev_get_adc(chg, ADC_CHANNEL_VBUS, &v, &m) == 0 &&
	    v >= 0 && v <= ARES_VBUS_MAX_UV) {
		ares_bat.vbus_uv = v;
		ares_bat.vbus_valid = true;
	}
}

/* external power (VBUS) present ? */
static int ares_bat_online(void)
{
	ares_refresh();
	if (ares_bat.vbus_valid && ares_bat.vbus_uv >= ARES_VBUS_PRESENT_UV)
		return 1;
	return 0;
}

static int ares_bat_soc(void)
{
	ares_refresh();
	if (ares_bat.v_valid)
		return ares_vbat_to_soc(ares_bat.uv);
	return 50;
}

/* v4: status follows real VBUS (not CHG_EN alone) */
static int ares_bat_status(void)
{
	ares_refresh();
	if (!ares_bat.vbus_valid)
		return POWER_SUPPLY_STATUS_NOT_CHARGING;	/* cannot confirm VBUS */
	if (ares_bat.vbus_uv < ARES_VBUS_PRESENT_UV)
		return POWER_SUPPLY_STATUS_NOT_CHARGING;	/* unplugged */
	if (ares_bat.en_valid && ares_bat.enabled)
		return POWER_SUPPLY_STATUS_CHARGING;
	return POWER_SUPPLY_STATUS_NOT_CHARGING;
}

static int ares_bat_get_property(struct power_supply *psy,
				 enum power_supply_property psp,
				 union power_supply_propval *val)
{
	int soc;

	ares_refresh();
	soc = ares_bat_soc();

	switch (psp) {
	case POWER_SUPPLY_PROP_STATUS:
		val->intval = ares_bat_status();
		break;
	case POWER_SUPPLY_PROP_ONLINE:
		val->intval = ares_bat_online();
		break;
	case POWER_SUPPLY_PROP_PRESENT:
		val->intval = 1;
		break;
	case POWER_SUPPLY_PROP_TECHNOLOGY:
		val->intval = POWER_SUPPLY_TECHNOLOGY_LION;
		break;
	case POWER_SUPPLY_PROP_CAPACITY:
		val->intval = soc;
		break;
	case POWER_SUPPLY_PROP_CAPACITY_LEVEL:
		if (soc >= 100)
			val->intval = POWER_SUPPLY_CAPACITY_LEVEL_FULL;
		else if (soc >= 80)
			val->intval = POWER_SUPPLY_CAPACITY_LEVEL_HIGH;
		else if (soc >= 20)
			val->intval = POWER_SUPPLY_CAPACITY_LEVEL_NORMAL;
		else if (soc > 0)
			val->intval = POWER_SUPPLY_CAPACITY_LEVEL_LOW;
		else
			val->intval = POWER_SUPPLY_CAPACITY_LEVEL_CRITICAL;
		break;
	case POWER_SUPPLY_PROP_VOLTAGE_NOW:
		val->intval = ares_bat.v_valid ? ares_bat.uv : 3900000;
		break;
	case POWER_SUPPLY_PROP_CURRENT_NOW:
		val->intval = ares_bat.i_valid ? ares_bat.ua : 0;
		break;
	case POWER_SUPPLY_PROP_TEMP:
		val->intval = ares_bat.t_valid ? ares_bat.temp10 : 250;
		break;
	case POWER_SUPPLY_PROP_HEALTH:
		val->intval = POWER_SUPPLY_HEALTH_GOOD;
		break;
	case POWER_SUPPLY_PROP_CHARGE_FULL_DESIGN:
	case POWER_SUPPLY_PROP_CHARGE_FULL:
		val->intval = 4000000;	/* uAh */
		break;
	case POWER_SUPPLY_PROP_CHARGE_NOW:
	case POWER_SUPPLY_PROP_CHARGE_COUNTER:
		val->intval = 40000 * soc;	/* uAh (4.0Ah * soc%) */
		break;
	case POWER_SUPPLY_PROP_CONSTANT_CHARGE_VOLTAGE_MAX:
		val->intval = 4450000;
		break;
	case POWER_SUPPLY_PROP_MODEL_NAME:
		val->strval = "ares-battery-adc-bridge";
		break;
	case POWER_SUPPLY_PROP_MANUFACTURER:
		val->strval = "Mediatek";
		break;
	default:
		return -EINVAL;
	}
	return 0;
}

static enum power_supply_property ares_bat_props[] = {
	POWER_SUPPLY_PROP_STATUS,
	POWER_SUPPLY_PROP_ONLINE,
	POWER_SUPPLY_PROP_PRESENT,
	POWER_SUPPLY_PROP_TECHNOLOGY,
	POWER_SUPPLY_PROP_CAPACITY,
	POWER_SUPPLY_PROP_CAPACITY_LEVEL,
	POWER_SUPPLY_PROP_VOLTAGE_NOW,
	POWER_SUPPLY_PROP_CURRENT_NOW,
	POWER_SUPPLY_PROP_TEMP,
	POWER_SUPPLY_PROP_HEALTH,
	POWER_SUPPLY_PROP_CHARGE_FULL_DESIGN,
	POWER_SUPPLY_PROP_CHARGE_FULL,
	POWER_SUPPLY_PROP_CHARGE_NOW,
	POWER_SUPPLY_PROP_CHARGE_COUNTER,
	POWER_SUPPLY_PROP_CONSTANT_CHARGE_VOLTAGE_MAX,
	POWER_SUPPLY_PROP_MODEL_NAME,
	POWER_SUPPLY_PROP_MANUFACTURER,
};

static const struct power_supply_desc ares_bat_desc = {
	.name			= "battery",
	.type			= POWER_SUPPLY_TYPE_BATTERY,
	.properties		= ares_bat_props,
	.num_properties		= ARRAY_SIZE(ares_bat_props),
	.get_property		= ares_bat_get_property,
	.no_thermal		= true,
};

/* v4: periodic monitor -> log state changes + notify power_supply_changed */
static void ares_bat_mon_work(struct work_struct *work)
{
	int online = ares_bat_online();
	int status = ares_bat_status();
	int soc = ares_bat_soc();
	int uv = ares_bat.v_valid ? ares_bat.uv : 0;
	int ua = ares_bat.i_valid ? ares_bat.ua : 0;
	int t10 = ares_bat.t_valid ? ares_bat.temp10 : 0;

	if (!ares_last.inited || online != ares_last.online ||
	    status != ares_last.status || soc != ares_last.soc ||
	    uv != ares_last.uv || ua != ares_last.ua || t10 != ares_last.temp10) {
		ares_last.inited = true;
		ares_last.online = online;
		ares_last.status = status;
		ares_last.soc = soc;
		ares_last.uv = uv;
		ares_last.ua = ua;
		ares_last.temp10 = t10;
		pr_info("R-CHG1: batt update: online=%d status=%d soc=%d vbat=%d ibat=%d temp=%d\n",
			online, status, soc, uv, ua, t10);
		if (ares_psy)
			power_supply_changed(ares_psy);
	}
	schedule_delayed_work(&ares_bat_mon_work_struct,
			      msecs_to_jiffies(ARES_MON_INTERVAL_MS));
}

static int ares_bat_probe(struct platform_device *pdev)
{
	struct power_supply_config cfg = {};
	struct power_supply *psy;

	cfg.drv_data = NULL;
	psy = devm_power_supply_register(&pdev->dev, &ares_bat_desc, &cfg);
	if (IS_ERR(psy)) {
		dev_err(&pdev->dev, "R-CHG1: register battery psy fail %ld\n",
			PTR_ERR(psy));
		return PTR_ERR(psy);
	}
	ares_psy = psy;
	INIT_DELAYED_WORK(&ares_bat_mon_work_struct, ares_bat_mon_work);
	ares_mon_started = true;
	schedule_delayed_work(&ares_bat_mon_work_struct,
			      msecs_to_jiffies(ARES_MON_INTERVAL_MS));
	dev_info(&pdev->dev, "R-CHG1: battery power_supply registered (v4 live MT6360 ADC+VBUS bridge)\n");
	power_supply_changed(psy);
	return 0;
}

static int ares_bat_remove(struct platform_device *pdev)
{
	if (ares_mon_started) {
		cancel_delayed_work_sync(&ares_bat_mon_work_struct);
		ares_mon_started = false;
	}
	ares_psy = NULL;
	return 0;
}

static struct platform_driver ares_bat_driver = {
	.probe	= ares_bat_probe,
	.remove	= ares_bat_remove,
	.driver	= {
		.name	= ARES_BAT_DRVNAME,
	},
};

static struct platform_device *ares_bat_pdev;

static int __init ares_bat_init(void)
{
	int ret;

	ret = platform_driver_register(&ares_bat_driver);
	if (ret) {
		pr_err("R-CHG1: platform_driver_register fail %d\n", ret);
		return ret;
	}
	ares_bat_pdev = platform_device_register_simple(ARES_BAT_DRVNAME, -1,
							NULL, 0);
	if (IS_ERR(ares_bat_pdev)) {
		ret = PTR_ERR(ares_bat_pdev);
		platform_driver_unregister(&ares_bat_driver);
		return ret;
	}
	pr_info("R-CHG1: ares_battery_psy v4 loaded\n");
	return 0;
}

static void __exit ares_bat_exit(void)
{
	if (!IS_ERR_OR_NULL(ares_bat_pdev))
		platform_device_unregister(ares_bat_pdev);
	platform_driver_unregister(&ares_bat_driver);
}

module_init(ares_bat_init);
module_exit(ares_bat_exit);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("R-CHG1 v4 bridge: live MT6360-ADC+VBUS battery power_supply (MT6893 ares 6.6 TWRP)");
MODULE_AUTHOR("charger subagent");
