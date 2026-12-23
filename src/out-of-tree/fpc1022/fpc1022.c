// SPDX-License-Identifier: GPL-2.0
/*
 * R258: FPC1022 fingerprint SPI driver for MT6893 "ares" on kernel 6.6.
 *
 * Hardware (from 4.14 ares DT + 4.14 dmesg):
 *   - fingerprint = FPC1022 (HWID 0x1f12), on spi1@11010000 CS0
 *   - reset = GPIO14, IRQ = GPIO15 (EINT, rising edge)
 *   - DT child: spi1 { fingerprint@0 { compatible = "goodix,goodix-fp"; ... } }
 *
 * The stock 4.14 stack was two drivers:
 *   - goodix_cap/gf_spi_tee.c  : SPI driver on "goodix,goodix-fp"; only resets the
 *     chip and tries to read a Goodix chip id (fails: chip is FPC), but publishes
 *     the struct spi_device as global spi_fingerprint.
 *   - fpc/fpc1022_tee.c        : platform driver on "mediatek,fpc1022_irq"; reads
 *     FPC HWID over that spi_device, registers input "fpc_irq@fingerprint" and
 *     the GPIO15 EINT irq, creates the fpc sysfs attribute group.  TEE is only
 *     used by its (unused-in-TWRP) ioctl path.
 *
 * This is a trimmed, self-contained 6.6 port of the useful kernel side of the
 * 4.14 FPC1022 driver: bind the SPI child, reset the chip, read HWID over SPI,
 * register input device + threaded IRQ + sysfs.  No TEE / Goodix / display
 * notifier dependency.  Actual fingerprint matching needs the FPC TA/HAL and is
 * out of scope for TWRP bring-up.
 *
 * Original copyright: Copyright (c) 2015 Fingerprint Cards AB; Copyright (C) 2021 XiaoMi, Inc.
 */
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/init.h>
#include <linux/types.h>
#include <linux/spi/spi.h>
#include <linux/of.h>
#include <linux/of_gpio.h>
#include <linux/of_irq.h>
#include <linux/gpio.h>
#include <linux/delay.h>
#include <linux/input.h>
#include <linux/interrupt.h>
#include <linux/mutex.h>
#include <linux/atomic.h>
#include <linux/sysfs.h>
#include <linux/slab.h>
#include <linux/err.h>
#include <linux/string.h>
#include <linux/i2c.h>

/*
 * MT6360 LDO3 = "VFP" (fingerprint 1.8/3.3V LDO), on i2c5 address 0x64.
 * 4.14 goodix driver did regulator_get(NULL, "VFP") + regulator_enable().
 * 6.6 has no mt6360 MFD/regulator stack loaded in TWRP, so enable LDO3 here
 * directly over i2c using the MT6360 PMIC/LDO CRC8 protocol (same as
 * 6.6 drivers/mfd/mt6360-core.c regmap write/read and 4.14 mt6360_ldo_i2c.c):
 *   wire = [addr8, reg_encoded, val..., crc8(poly 0x7, msb), dummy]
 *   LDO3: enable_reg 0x05 mask 0x40 (mode bits 0x30, normal=0, sleep bit 0x04=0),
 *         vsel_reg   0x09 mask 0xff  (3.3V -> 0xd0 per ldo_vout_ranges2).
 */
#define MT6360_LDO_ADDR		0x64
#define MT6360_LDO3_EN_REG	0x05
#define MT6360_LDO3_VSEL_REG	0x09
#define MT6360_LDO3_EN_MASK	0x40
#define MT6360_LDO3_MODE_MASK	0x30
#define MT6360_LDO3_SLEEP_MASK	0x04
#define MT6360_LDO3_VSEL_3300	0xd0

static u8 mt6360_crc8(const u8 *data, int len)
{
	u8 crc = 0;
	int i, b;

	for (i = 0; i < len; i++) {
		crc ^= data[i];
		for (b = 0; b < 8; b++)
			crc = (crc & 0x80) ? (u8)((crc << 1) ^ 0x07) : (u8)(crc << 1);
	}
	return crc;
}

static int mt6360_ldo_read(struct i2c_adapter *adap, u8 reg, u8 *val)
{
	union i2c_smbus_data data;
	u8 chunk[8] = { 0 };
	int ret;

	chunk[0] = (MT6360_LDO_ADDR << 1) | 1;
	chunk[1] = reg & 0x3f;	/* 1-byte access -> size bits 0 */
	memset(&data, 0, sizeof(data));
	data.block[0] = 2;	/* 1 data byte + 1 crc byte */
	ret = i2c_smbus_xfer(adap, MT6360_LDO_ADDR, 0, I2C_SMBUS_READ,
			     chunk[1], I2C_SMBUS_I2C_BLOCK_DATA, &data);
	if (ret < 0)
		return ret;
	chunk[2] = data.block[1];
	chunk[3] = data.block[2];
	if (mt6360_crc8(chunk, 3) != chunk[3])
		return -EIO;
	*val = chunk[2];
	return 0;
}

static int mt6360_ldo_write(struct i2c_adapter *adap, u8 reg, u8 val)
{
	union i2c_smbus_data data;
	u8 chunk[8] = { 0 };

	chunk[0] = (MT6360_LDO_ADDR << 1);
	chunk[1] = reg & 0x3f;
	chunk[2] = val;
	chunk[3] = mt6360_crc8(chunk, 3);
	memset(&data, 0, sizeof(data));
	data.block[0] = 3;	/* val, crc, dummy */
	data.block[1] = val;
	data.block[2] = chunk[3];
	data.block[3] = 0;
	return i2c_smbus_xfer(adap, MT6360_LDO_ADDR, 0, I2C_SMBUS_WRITE,
			      chunk[1], I2C_SMBUS_I2C_BLOCK_DATA, &data);
}

/* Scan i2c adapters for MT6360 LDO bank (0x64) and turn LDO3 (VFP) on at 3.3V. */
static int mt6360_vfp_enable(struct device *dev)
{
	struct i2c_adapter *adap;
	u8 en = 0, vsel = 0;
	int bus, ret, found = -1;

	for (bus = 0; bus < 16; bus++) {
		adap = i2c_get_adapter(bus);
		if (!adap)
			continue;
		ret = mt6360_ldo_read(adap, MT6360_LDO3_EN_REG, &en);
		if (!ret) {
			found = bus;
			mt6360_ldo_read(adap, MT6360_LDO3_VSEL_REG, &vsel);
			dev_info(dev, "R258-FPC MT6360 LDO: found on i2c bus %d (0x%02x): LDO3 en_reg(0x05)=0x%02x vsel(0x09)=0x%02x\n",
				 bus, MT6360_LDO_ADDR, en, vsel);
			ret = mt6360_ldo_write(adap, MT6360_LDO3_VSEL_REG,
					       MT6360_LDO3_VSEL_3300);
			if (ret)
				dev_warn(dev, "R258-FPC MT6360 LDO: set vsel 3.3V failed: %d\n", ret);
			mt6360_ldo_write(adap, MT6360_LDO3_EN_REG,
					 (en & ~(MT6360_LDO3_MODE_MASK | MT6360_LDO3_SLEEP_MASK)) |
					 MT6360_LDO3_EN_MASK);
			usleep_range(2000, 3000);
			mt6360_ldo_read(adap, MT6360_LDO3_EN_REG, &en);
			mt6360_ldo_read(adap, MT6360_LDO3_VSEL_REG, &vsel);
			dev_info(dev, "R258-FPC MT6360 LDO3 (VFP) enabled: en_reg(0x05)=0x%02x vsel(0x09)=0x%02x (expect en bit0x40, vsel 0xd0=3.3V)\n",
				 en, vsel);
			i2c_put_adapter(adap);
			return 0;
		}
		i2c_put_adapter(adap);
	}
	dev_warn(dev, "R258-FPC MT6360 LDO: not found on i2c buses 0..15 (last ret=%d)\n", ret);
	return -ENODEV;
}

#define FPC102X_REG_HWID		252
#define FPC1542_CHIP			0x1C00
#define FPC1542SA_CHIP			0x1F00
#define FPC1542_CHIP_MASK_SENSOR_TYPE	0xff00

#define FPC_SPI_SPEED_HZ		1000000
#define FPC_RESET_LOW_US		5000
#define FPC_RESET_HIGH_US		100

static bool ldo_on = true;
module_param(ldo_on, bool, 0644);
MODULE_PARM_DESC(ldo_on, "R258: enable MT6360 LDO3 (VFP) over i2c before probe (default 1)");

struct fpc1022_data {
	struct device *dev;
	struct spi_device *spi;
	int irq_gpio;
	int rst_gpio;
	int irq_num;
	struct input_dev *idev;
	char idev_name[32];
	atomic_t wakeup_enabled;
	struct mutex lock;
	bool wait_finger_down;
};

static bool fpc1022_fp_exist;
static struct fpc1022_data *fpc1022;

static int fpc1022_hw_reset(struct fpc1022_data *d)
{
	if (d->rst_gpio < 0)
		return 0;

	/* 4.14 goodix probe sequence: low (~10ms) -> high -> wait; also mirrors
	 * fpc1022_tee.c hw_reset() high/low/high timings. */
	gpio_set_value_cansleep(d->rst_gpio, 1);
	usleep_range(100, 200);
	gpio_set_value_cansleep(d->rst_gpio, 0);
	usleep_range(10000, 10500);
	gpio_set_value_cansleep(d->rst_gpio, 1);
	usleep_range(10000, 10500);

	dev_info(d->dev, "R258-FPC hw_reset done, GPIO_GET(irq_gpio=%d)=%d\n",
		 d->irq_gpio, d->irq_gpio >= 0 ? gpio_get_value(d->irq_gpio) : -1);
	return 0;
}

/* Same SPI transaction as 4.14 fpc1022_tee.c spi_read_hwid():
 *   tx {0xFC}, delay 5us, then full-duplex 2-byte read into tmp+4. */
static int fpc1022_spi_read_hwid(struct spi_device *spi, u8 *rx_buf)
{
	struct spi_message msg;
	struct spi_transfer xfer[2];
	u8 tmp_buf[10] = { 0 };
	int error;

	memset(xfer, 0, sizeof(xfer));
	tmp_buf[0] = FPC102X_REG_HWID;

	spi_message_init(&msg);

	xfer[0].tx_buf = tmp_buf;
	xfer[0].len = 1;
	xfer[0].delay.value = 5;
	xfer[0].delay.unit = SPI_DELAY_UNIT_USECS;
	xfer[0].speed_hz = FPC_SPI_SPEED_HZ;
	spi_message_add_tail(&xfer[0], &msg);

	xfer[1].tx_buf = tmp_buf + 2;
	xfer[1].rx_buf = tmp_buf + 4;
	xfer[1].len = 2;
	xfer[1].delay.value = 5;
	xfer[1].delay.unit = SPI_DELAY_UNIT_USECS;
	xfer[1].speed_hz = FPC_SPI_SPEED_HZ;
	spi_message_add_tail(&xfer[1], &msg);

	error = spi_sync(spi, &msg);
	if (error)
		dev_err(&spi->dev, "R258-FPC spi_sync failed: %d\n", error);

	memcpy(rx_buf, tmp_buf + 4, 2);
	return error;
}

static int fpc1022_check_hwid(struct spi_device *spi)
{
	u8 buf[2] = { 0 };
	u16 hwid;
	int attempt;

	for (attempt = 0; attempt < 4; attempt++) {
		if (attempt) {
			/* toggle reset again and retry */
			if (fpc1022)
				fpc1022_hw_reset(fpc1022);
			msleep(10);
		}
		fpc1022_spi_read_hwid(spi, buf);
		hwid = (buf[0] << 8) | buf[1];
		dev_info(&spi->dev,
			 "R258-FPC attempt %d: fpc1022 chip version is 0x%x, 0x%x (hwid=0x%04x)\n",
			 attempt, buf[0], buf[1], hwid);
		if (((FPC1542_CHIP_MASK_SENSOR_TYPE & hwid) == FPC1542_CHIP) ||
		    ((FPC1542_CHIP_MASK_SENSOR_TYPE & hwid) == FPC1542SA_CHIP)) {
			dev_info(&spi->dev, "R258-FPC match hardware_id = 0x%x is true\n", hwid);
			return 0;
		}
	}
	dev_err(&spi->dev, "R258-FPC check_hwid failed\n");
	return -ENODEV;
}

/* ---------------- sysfs (names kept identical to 4.14 fpc1022) ---------------- */

static ssize_t hw_reset_set(struct device *dev, struct device_attribute *attr,
			    const char *buf, size_t count)
{
	struct fpc1022_data *d = dev_get_drvdata(dev);

	if (!strncmp(buf, "reset", strlen("reset")))
		fpc1022_hw_reset(d);
	else
		return -EINVAL;
	return count;
}
static DEVICE_ATTR(hw_reset, S_IWUSR, NULL, hw_reset_set);

static ssize_t wakeup_enable_set(struct device *dev, struct device_attribute *attr,
				 const char *buf, size_t count)
{
	return count;
}
static DEVICE_ATTR(wakeup_enable, S_IWUSR, NULL, wakeup_enable_set);

static ssize_t do_wakeup_set(struct device *dev, struct device_attribute *attr,
			     const char *buf, size_t count)
{
	struct fpc1022_data *d = dev_get_drvdata(dev);

	if (count > 0) {
		input_report_key(d->idev, KEY_POWER, 1);
		input_report_key(d->idev, KEY_POWER, 0);
		input_sync(d->idev);
	} else {
		return -EINVAL;
	}
	return count;
}
static DEVICE_ATTR(do_wakeup, S_IWUSR, NULL, do_wakeup_set);

static ssize_t clk_enable_set(struct device *dev, struct device_attribute *attr,
			      const char *buf, size_t count)
{
	/* 6.6 spi-mt65xx keeps the SPI clock prepared; nothing to toggle here. */
	dev_info(dev, "R258-FPC clk_enable noop (%d)\n", (int)buf[0]);
	return count;
}
static DEVICE_ATTR(clk_enable, S_IWUSR, NULL, clk_enable_set);

static ssize_t irq_get(struct device *dev, struct device_attribute *attr, char *buffer)
{
	struct fpc1022_data *d = dev_get_drvdata(dev);
	int val = d->irq_gpio >= 0 ? gpio_get_value(d->irq_gpio) : -1;

	return scnprintf(buffer, PAGE_SIZE, "%i\n", val);
}

static ssize_t irq_ack(struct device *dev, struct device_attribute *attr,
		       const char *buffer, size_t count)
{
	return count;
}
static DEVICE_ATTR(irq, S_IRUSR | S_IWUSR, irq_get, irq_ack);

static ssize_t fingerdown_wait_set(struct device *dev, struct device_attribute *attr,
				   const char *buf, size_t count)
{
	struct fpc1022_data *d = dev_get_drvdata(dev);

	if (!strncmp(buf, "enable", strlen("enable")))
		d->wait_finger_down = true;
	else if (!strncmp(buf, "disable", strlen("disable")))
		d->wait_finger_down = false;
	else
		return -EINVAL;
	return count;
}
static DEVICE_ATTR(fingerdown_wait, S_IWUSR, NULL, fingerdown_wait_set);

static ssize_t fpc_ic_is_exist(struct device *dev, struct device_attribute *attr,
			       char *buffer)
{
	return scnprintf(buffer, PAGE_SIZE, "%i\n", fpc1022_fp_exist ? 1 : 0);
}
static DEVICE_ATTR(fpid_get, S_IRUSR | S_IWUSR, fpc_ic_is_exist, NULL);

static struct attribute *fpc1022_attributes[] = {
	&dev_attr_hw_reset.attr,
	&dev_attr_wakeup_enable.attr,
	&dev_attr_do_wakeup.attr,
	&dev_attr_clk_enable.attr,
	&dev_attr_irq.attr,
	&dev_attr_fpid_get.attr,
	&dev_attr_fingerdown_wait.attr,
	NULL
};

static const struct attribute_group fpc1022_attribute_group = {
	.attrs = fpc1022_attributes,
};

static irqreturn_t fpc1022_irq_handler(int irq, void *handle)
{
	struct fpc1022_data *d = handle;

	dev_dbg(d->dev, "R258-FPC irq %d\n", irq);
	sysfs_notify(&d->dev->kobj, NULL, dev_attr_irq.attr.name);
	return IRQ_HANDLED;
}

/* ---------------- probe / remove ---------------- */

static int fpc1022_probe(struct spi_device *spi)
{
	struct device *dev = &spi->dev;
	struct device_node *np = dev->of_node;
	struct fpc1022_data *d;
	const char *idev_name;
	int ret, irq_gpio = -1, rst_gpio = -1, irq;

	dev_info(dev, "R258-FPC fpc1022_spi_probe: enter (compatible=%s)\n",
		 np && np->name ? np->name : "?");

	if (!np)
		return -EINVAL;

	d = devm_kzalloc(dev, sizeof(*d), GFP_KERNEL);
	if (!d)
		return -ENOMEM;
	d->dev = dev;
	d->spi = spi;
	d->irq_gpio = -1;
	d->rst_gpio = -1;
	mutex_init(&d->lock);
	atomic_set(&d->wakeup_enabled, 1);
	dev_set_drvdata(dev, d);
	fpc1022 = d;

	spi->mode = SPI_MODE_0;
	spi->bits_per_word = 8;
	ret = spi_setup(spi);
	if (ret)
		dev_warn(dev, "R258-FPC spi_setup failed: %d (continue)\n", ret);

	/* reset gpio: prefer fpc,gpio_reset, fallback standard reset-gpios */
	rst_gpio = of_get_named_gpio(np, "fpc,gpio_reset", 0);
	if (!gpio_is_valid(rst_gpio))
		rst_gpio = of_get_named_gpio(np, "reset-gpios", 0);
	if (gpio_is_valid(rst_gpio)) {
		ret = devm_gpio_request_one(dev, rst_gpio, GPIOF_OUT_INIT_HIGH,
					    "fpc1022-reset");
		if (ret) {
			dev_err(dev, "R258-FPC request reset gpio %d failed: %d\n",
				rst_gpio, ret);
			rst_gpio = -1;
			ret = 0;
		}
	}
	d->rst_gpio = rst_gpio;
	dev_info(dev, "R258-FPC reset gpio = %d\n", d->rst_gpio);

	/* irq gpio: fpc,gpio_irq (GPIO15) -> legacy gpio -> irq */
	irq_gpio = of_get_named_gpio(np, "fpc,gpio_irq", 0);
	if (gpio_is_valid(irq_gpio)) {
		ret = devm_gpio_request_one(dev, irq_gpio, GPIOF_IN, "fpc1022-irq");
		if (ret) {
			dev_err(dev, "R258-FPC request irq gpio %d failed: %d\n",
				irq_gpio, ret);
			irq_gpio = -1;
			ret = 0;
		}
	}
	d->irq_gpio = irq_gpio;
	dev_info(dev, "R258-FPC irq gpio = %d\n", d->irq_gpio);

	irq = of_irq_get(np, 0);
	if (irq > 0) {
		d->irq_num = irq;
	} else if (gpio_is_valid(irq_gpio)) {
		d->irq_num = gpio_to_irq(irq_gpio);
	} else {
		d->irq_num = 0;
	}
	dev_info(dev, "R258-FPC irq_num = %d (of_irq_get=%d)\n", d->irq_num, irq);
	if (d->irq_num <= 0) {
		dev_err(dev, "R258-FPC no usable irq, abort probe\n");
		return -ENXIO;
	}

	/* R258: power the VFP LDO (MT6360 LDO3) before reset/HWID (4.14 goodix
	 * driver did regulator_get(NULL,"VFP")+regulator_enable(); 6.6 TWRP has
	 * no mt6359/mt6360 regulator stack loaded). */
	if (ldo_on)
		mt6360_vfp_enable(dev);

	/* reset + read HWID over SPI */
	fpc1022_hw_reset(d);
	ret = fpc1022_check_hwid(spi);
	if (ret) {
		fpc1022_fp_exist = false;
		dev_err(dev, "R258-FPC probe FAIL: no FPC1022 answer (ret=%d)\n", ret);
		return ret;
	}
	fpc1022_fp_exist = true;

	/* input device: fpc_irq@fingerprint (4.14: /dev/input/input7) */
	d->idev = devm_input_allocate_device(dev);
	if (!d->idev) {
		dev_err(dev, "R258-FPC failed to allocate input device\n");
		return -ENOMEM;
	}
	input_set_capability(d->idev, EV_MSC, MSC_SCAN);
	if (!of_property_read_string(np, "input-device-name", &idev_name)) {
		d->idev->name = idev_name;
	} else {
		snprintf(d->idev_name, sizeof(d->idev_name), "fpc_irq@%s", dev_name(dev));
		d->idev->name = d->idev_name;
	}
	set_bit(EV_KEY, d->idev->evbit);
	set_bit(EV_PWR, d->idev->evbit);
	set_bit(KEY_WAKEUP, d->idev->keybit);
	set_bit(KEY_POWER, d->idev->keybit);
	ret = input_register_device(d->idev);
	if (ret) {
		dev_err(dev, "R258-FPC input_register_device failed: %d\n", ret);
		return ret;
	}
	dev_info(dev, "R258-FPC input device registered: %s\n", d->idev->name);

	ret = devm_request_threaded_irq(dev, d->irq_num, NULL, fpc1022_irq_handler,
					IRQF_TRIGGER_RISING | IRQF_ONESHOT,
					dev_name(dev), d);
	if (ret) {
		dev_err(dev, "R258-FPC devm_request_threaded_irq(%d) failed: %d\n",
			d->irq_num, ret);
		input_unregister_device(d->idev);
		d->idev = NULL;
		return ret;
	}
	dev_info(dev, "R258-FPC requested irq %d\n", d->irq_num);

	ret = sysfs_create_group(&dev->kobj, &fpc1022_attribute_group);
	if (ret) {
		dev_err(dev, "R258-FPC sysfs_create_group failed: %d\n", ret);
		input_unregister_device(d->idev);
		d->idev = NULL;
		return ret;
	}

	dev_info(dev, "R258-FPC probe OK: FPC1022 hwid=0x1f12, input=%s, irq=%d, gpio rst=%d irq=%d\n",
		 d->idev->name, d->irq_num, d->rst_gpio, d->irq_gpio);
	return 0;
}

static void fpc1022_remove(struct spi_device *spi)
{
	struct device *dev = &spi->dev;
	struct fpc1022_data *d = dev_get_drvdata(dev);

	sysfs_remove_group(&dev->kobj, &fpc1022_attribute_group);
	if (d) {
		input_unregister_device(d->idev);
		d->idev = NULL;
		mutex_destroy(&d->lock);
	}
	fpc1022 = NULL;
	fpc1022_fp_exist = false;
}

static const struct of_device_id fpc1022_of_match[] = {
	{ .compatible = "goodix,goodix-fp" },
	{ .compatible = "mediatek,fingerprint" },
	{ .compatible = "fpc,fpc1022" },
	{ }
};
MODULE_DEVICE_TABLE(of, fpc1022_of_match);

static const struct spi_device_id fpc1022_spi_id[] = {
	{ "goodix-fp", 0 },
	{ "fpc1022", 0 },
	{ }
};
MODULE_DEVICE_TABLE(spi, fpc1022_spi_id);

static struct spi_driver fpc1022_spi_driver = {
	.driver = {
		.name = "fpc1022_fp",
		.of_match_table = fpc1022_of_match,
	},
	.probe = fpc1022_probe,
	.remove = fpc1022_remove,
	.id_table = fpc1022_spi_id,
};

module_spi_driver(fpc1022_spi_driver);

MODULE_LICENSE("GPL v2");
MODULE_AUTHOR("R258 port for MT6893 ares (orig. Fingerprint Cards AB / XiaoMi)");
MODULE_DESCRIPTION("FPC1022 fingerprint SPI driver (SPI1, GPIO14 reset, GPIO15 irq) for 6.6");
