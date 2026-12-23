// SPDX-License-Identifier: GPL-2.0
/*
 * Redmi K40 Gaming (ares) shoulder keys + hall sensors.
 * Ported from 4.14 ares-kernel drivers/misc/mi_gamekey.c to 6.6 (SOC-IO GK1).
 *
 * DT: gamekey { compatible = "xm,gamekey";
 *              key_left=<&pio 111 0>; key_right=<&pio 112 0>;
 *              hall_left=<&pio 4 0>; hall_right=<&pio 5 0>;
 *              debounce_time=<5>;
 *              pinctrl-names="gamekey_active","gamekey_suspend"; }
 *
 * Input: name "xm_gamekey": EV_KEY KEY_F1 (left) / KEY_F2 (right);
 *        EV_SW SW_HALL_LEFT (0x13) / SW_HALL_RIGHT (0x14).
 * Keys are active-low (KEY_DOWN_LEVEL = 0); hall outputs low when "out".
 *
 * 6.6 notes:
 *  - of_get_named_gpio_flags is gone -> of_get_named_gpio.
 *  - gpio_request_array / gpio_to_irq / gpio_get_value: use devm_gpio_request_one
 *    + linux/gpio.h inlines.
 *  - pinctrl state selection is attempted (gamekey_active) but non-fatal; the
 *    active state sets bias-pull-up on GPIO111/112.  As a deterministic
 *    fallback the same PU/PD/IES bits are written directly (iocfg_bm +
 *    0x00a0/0x0080/0x0060, bit24 for GPIO111, bit26 for GPIO112), exactly the
 *    fields pinctrl-mt6893 uses.
 */
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/platform_device.h>
#include <linux/of.h>
#include <linux/of_gpio.h>
#include <linux/gpio.h>
#include <linux/input.h>
#include <linux/interrupt.h>
#include <linux/delay.h>
#include <linux/jiffies.h>
#include <linux/wait.h>
#include <linux/poll.h>
#include <linux/miscdevice.h>
#include <linux/slab.h>
#include <linux/uaccess.h>
#include <linux/io.h>
#include <linux/pinctrl/consumer.h>

#define GK_NAME			"xm_gamekey"
#define GK_KEY_DOWN_LEVEL	0
#define GK_HALL_OUT_LEVEL	0
#define GK_DEFAULT_DEBOUNCE	5

#ifndef SW_HALL_LEFT
#define SW_HALL_LEFT		0x13
#endif
#ifndef SW_HALL_RIGHT
#define SW_HALL_RIGHT		0x14
#endif

enum {
	GK_HALL_LEFT = 0,
	GK_HALL_RIGHT,
	GK_KEY_LEFT,
	GK_KEY_RIGHT,
	GK_GPIO_MAX,
};

static const char * const gk_pin_names[GK_GPIO_MAX] = {
	"hall_left", "hall_right", "key_left", "key_right"
};
static const char * const gk_irq_names[GK_GPIO_MAX] = {
	"hall_l_irq", "hall_r_irq", "key_l_irq", "key_r_irq"
};

struct gamekey_core;

struct gk_pin {
	struct gamekey_core *core;
	int idx;
};

struct gamekey_core {
	struct device *dev;
	struct input_dev *input_dev;
	struct pinctrl *pctl;
	struct pinctrl_state *active;
	struct pinctrl_state *suspend;
	int gpio[GK_GPIO_MAX];
	int irq[GK_GPIO_MAX];
	struct gk_pin pin[GK_GPIO_MAX];
	int debounce_ms;
	int stable_ms;		/* two-sample stability window (>= 20 ms) */
	bool event_update;
	char sts[GK_GPIO_MAX];
};

static struct gamekey_core *g_core;
static DECLARE_WAIT_QUEUE_HEAD(event_wait);

static ssize_t gk_read(struct file *filp, char __user *buf, size_t count,
		       loff_t *ppos)
{
	char sts[GK_GPIO_MAX];
	int ret;

	if (!g_core)
		return -ENODEV;
	if (count != GK_GPIO_MAX)
		return -EINVAL;
	memcpy(sts, g_core->sts, sizeof(sts));
	ret = copy_to_user(buf, sts, sizeof(sts));
	return ret ? -EFAULT : count;
}

static ssize_t gk_write(struct file *filp, const char __user *buf,
			size_t count, loff_t *ppos)
{
	return count;
}

static unsigned int gk_poll(struct file *file, poll_table *wait)
{
	struct gamekey_core *core = g_core;
	unsigned long req;
	int mask = 0;

	if (!core)
		return POLLERR;
	req = poll_requested_events(wait);
	if (req & (POLLIN | POLLRDNORM)) {
		poll_wait(file, &event_wait, wait);
		if (core->event_update) {
			mask = POLLIN | POLLRDNORM;
			core->event_update = false;
		}
	}
	return mask;
}

static const struct file_operations gk_fops = {
	.owner = THIS_MODULE,
	.read = gk_read,
	.write = gk_write,
	.poll = gk_poll,
};

static struct miscdevice gk_misc = {
	.minor = MISC_DYNAMIC_MINOR,
	.name = "gamekey",
	.fops = &gk_fops,
};

/*
 * Read one pin and debounce in software.  The two samples are spaced by the
 * stability window (>= 20 ms, GK2): the shoulder-key switches show a second
 * edge ~16 ms after the first (mechanical bounce), so a 5 ms window let a
 * duplicate IRQ run through.  -1 if the level is not stable yet.
 */
static int gk_detect(struct gamekey_core *core, int idx)
{
	int v1, v2;
	int stable = 0;

	v1 = gpio_get_value(core->gpio[idx]);
	msleep(core->stable_ms);
	v2 = gpio_get_value(core->gpio[idx]);
	if (v1 == v2)
		stable = 1;

	if (!stable) {
		pr_debug("gamekey: pin %s unstable (%d/%d)\n",
			 gk_pin_names[idx], v1, v2);
		return -1;
	}

	switch (idx) {
	case GK_HALL_LEFT:
	case GK_HALL_RIGHT:
		return (v1 == GK_HALL_OUT_LEVEL) ? 1 : 0;
	case GK_KEY_LEFT:
	case GK_KEY_RIGHT:
		return (v1 == GK_KEY_DOWN_LEVEL) ? 1 : 0;
	}
	return -1;
}

static int gk_detect_timeout(struct gamekey_core *core, int idx, int ms)
{
	int sts = -1;
	unsigned long timeout = jiffies + msecs_to_jiffies(ms);

	while (time_before(jiffies, timeout)) {
		sts = gk_detect(core, idx);
		if (sts >= 0)
			break;
		msleep(20);
	}
	return sts;
}

static irqreturn_t gk_thread_handler(int irq, void *data)
{
	struct gk_pin *pc = data;
	struct gamekey_core *core = pc->core;
	int idx = pc->idx;
	int sts;
	unsigned long flags;

	sts = gk_detect(core, idx);
	if (sts < 0)
		return IRQ_HANDLED;

	/*
	 * GK2: ignore an IRQ that did not change the reported state.  The key
	 * switches bounce: a second edge arrives ~16 ms after the first and
	 * re-runs the handler while the level is the same as the state we
	 * already reported.  Without this check every press/release was
	 * reported twice (rs = KEY_F1/F2 duplicate; input core hides most of
	 * it but the log/IRQ noise and any transient flap are real).
	 */
	if (sts == core->sts[idx]) {
		pr_info("gamekey: %s no state change (still %d) -> ignored\n",
			gk_pin_names[idx], sts);
		return IRQ_HANDLED;
	}

	local_irq_save(flags);
	core->sts[idx] = sts;
	switch (idx) {
	case GK_HALL_LEFT:
		input_event(core->input_dev, EV_SW, SW_HALL_LEFT, sts);
		pr_info("gamekey: hall_left -> SW_HALL_LEFT=%d\n", sts);
		break;
	case GK_HALL_RIGHT:
		input_event(core->input_dev, EV_SW, SW_HALL_RIGHT, sts);
		pr_info("gamekey: hall_right -> SW_HALL_RIGHT=%d\n", sts);
		break;
	case GK_KEY_LEFT:
		input_event(core->input_dev, EV_KEY, KEY_F1, sts);
		pr_info("gamekey: key_left %s -> KEY_F1=%d\n",
			sts ? "pressed" : "released", sts);
		break;
	case GK_KEY_RIGHT:
		input_event(core->input_dev, EV_KEY, KEY_F2, sts);
		pr_info("gamekey: key_right %s -> KEY_F2=%d\n",
			sts ? "pressed" : "released", sts);
		break;
	}
	input_sync(core->input_dev);
	core->event_update = true;
	local_irq_restore(flags);
	wake_up_interruptible(&event_wait);
	return IRQ_HANDLED;
}

/*
 * Raw fallback: pull-up + input-enable on GPIO111 (key_left) and GPIO112
 * (key_right); fields from pinctrl-mt6893.c: iocfg_bm (reg_bases index 2,
 * 0x11d10000) PU +0xa0 / PD +0x80 / IES +0x60, bits 24 & 26.
 */
static void gk_raw_key_pullup(void)
{
	void __iomem *b;
	u32 pu, pd, ies;
	const u32 bits = (1u << 24) | (1u << 26);

	b = ioremap(0x11d10000, 0x200);
	if (!b) {
		pr_err("gamekey: ioremap iocfg_bm failed\n");
		return;
	}
	pd = readl(b + 0x80);
	pu = readl(b + 0xa0);
	ies = readl(b + 0x60);
	writel(pd & ~bits, b + 0x80);
	writel(pu | bits, b + 0xa0);
	writel(ies | bits, b + 0x60);
	pr_info("gamekey: raw pullup: pu=%08x pd=%08x ies=%08x\n",
		readl(b + 0xa0), readl(b + 0x80), readl(b + 0x60));
	iounmap(b);
}

static int gk_input_init(struct gamekey_core *core)
{
	struct input_dev *idev;
	int ret;

	idev = devm_input_allocate_device(core->dev);
	if (!idev) {
		dev_err(core->dev, "gamekey: allocate input dev failed\n");
		return -ENOMEM;
	}
	idev->name = GK_NAME;
	idev->id.bustype = BUS_HOST;
	idev->id.vendor = 0x2717;
	idev->id.product = 0x0628;
	idev->dev.parent = core->dev;

	input_set_capability(idev, EV_SW, SW_HALL_LEFT);
	input_set_capability(idev, EV_SW, SW_HALL_RIGHT);
	input_set_capability(idev, EV_KEY, KEY_F1);
	input_set_capability(idev, EV_KEY, KEY_F2);
	input_set_capability(idev, EV_SYN, SYN_REPORT);
	core->input_dev = idev;

	ret = input_register_device(idev);
	if (ret) {
		dev_err(core->dev, "gamekey: input_register_device failed (%d)\n", ret);
		return ret;
	}
	dev_info(core->dev, "gamekey: input dev '%s' registered (KEY_F1/KEY_F2/SW_HALL_L/R)\n",
		 GK_NAME);
	return 0;
}

static void gk_pinctrl_init(struct gamekey_core *core)
{
	int ret;

	core->pctl = devm_pinctrl_get(core->dev);
	if (IS_ERR_OR_NULL(core->pctl)) {
		pr_info("gamekey: devm_pinctrl_get failed (%ld), rely on raw pullup\n",
			PTR_ERR(core->pctl));
		core->pctl = NULL;
		return;
	}
	core->active = pinctrl_lookup_state(core->pctl, "gamekey_active");
	if (IS_ERR_OR_NULL(core->active)) {
		pr_info("gamekey: no gamekey_active state (%ld)\n",
			PTR_ERR(core->active));
		core->active = NULL;
		return;
	}
	ret = pinctrl_select_state(core->pctl, core->active);
	pr_info("gamekey: pinctrl_select_state(gamekey_active) rc=%d\n", ret);
}

static int gk_probe(struct platform_device *pdev)
{
	struct gamekey_core *core;
	struct device_node *np = pdev->dev.of_node;
	u32 debounce = GK_DEFAULT_DEBOUNCE;
	int i, ret;

	pr_info("gamekey: probe start (compatible=xm,gamekey)\n");
	if (!np)
		return -ENODEV;

	core = devm_kzalloc(&pdev->dev, sizeof(*core), GFP_KERNEL);
	if (!core)
		return -ENOMEM;
	core->dev = &pdev->dev;
	platform_set_drvdata(pdev, core);

	if (!of_property_read_u32(np, "debounce_time", &debounce))
		core->debounce_ms = debounce;
	else
		core->debounce_ms = GK_DEFAULT_DEBOUNCE;
	if (core->debounce_ms <= 0 || core->debounce_ms > 200)
		core->debounce_ms = GK_DEFAULT_DEBOUNCE;
	/* GK2: >= 20 ms two-sample window to cover the ~16 ms switch bounce */
	core->stable_ms = core->debounce_ms + 15;
	if (core->stable_ms < 20)
		core->stable_ms = 20;
	pr_info("gamekey: debounce=%dms (stability window %dms)\n",
		core->debounce_ms, core->stable_ms);

	for (i = 0; i < GK_GPIO_MAX; i++) {
		core->gpio[i] = of_get_named_gpio(np, gk_pin_names[i], 0);
		if (core->gpio[i] < 0) {
			dev_err(core->dev, "gamekey: no gpio '%s' (%d)\n",
				gk_pin_names[i], core->gpio[i]);
			return -ENODEV;
		}
		ret = devm_gpio_request_one(core->dev, core->gpio[i],
					    GPIOF_DIR_IN, gk_pin_names[i]);
		if (ret) {
			dev_err(core->dev, "gamekey: gpio_request_one('%s'=%d) failed %d\n",
				gk_pin_names[i], core->gpio[i], ret);
			return ret;
		}
		core->irq[i] = gpio_to_irq(core->gpio[i]);
		pr_info("gamekey: %s gpio=%d irq=%d level=%d\n",
			gk_pin_names[i], core->gpio[i], core->irq[i],
			gpio_get_value(core->gpio[i]));
		if (core->irq[i] <= 0) {
			dev_err(core->dev, "gamekey: gpio_to_irq(%s) failed %d\n",
				gk_pin_names[i], core->irq[i]);
			return -EINVAL;
		}
	}

	ret = gk_input_init(core);
	if (ret)
		return ret;

	gk_pinctrl_init(core);
	gk_raw_key_pullup();

	g_core = core;
	for (i = 0; i < GK_GPIO_MAX; i++) {
		core->pin[i].core = core;
		core->pin[i].idx = i;
		ret = devm_request_threaded_irq(core->dev, core->irq[i], NULL,
						gk_thread_handler,
						IRQF_TRIGGER_RISING |
						IRQF_TRIGGER_FALLING |
						IRQF_ONESHOT,
						gk_irq_names[i], &core->pin[i]);
		if (ret) {
			dev_err(core->dev, "gamekey: request irq %s (%d) failed %d\n",
				gk_irq_names[i], core->irq[i], ret);
			g_core = NULL;
			return ret;
		}
	}

	/* report initial state */
	for (i = 0; i < GK_GPIO_MAX; i++)
		core->sts[i] = gk_detect_timeout(core, i, 500);
	pr_info("gamekey: initial state: hall_l=%d hall_r=%d key_l=%d key_r=%d\n",
		core->sts[GK_HALL_LEFT], core->sts[GK_HALL_RIGHT],
		core->sts[GK_KEY_LEFT], core->sts[GK_KEY_RIGHT]);
	input_event(core->input_dev, EV_SW, SW_HALL_LEFT, core->sts[GK_HALL_LEFT]);
	input_event(core->input_dev, EV_SW, SW_HALL_RIGHT, core->sts[GK_HALL_RIGHT]);
	input_event(core->input_dev, EV_KEY, KEY_F1, core->sts[GK_KEY_LEFT]);
	input_event(core->input_dev, EV_KEY, KEY_F2, core->sts[GK_KEY_RIGHT]);
	input_sync(core->input_dev);

	gk_misc.parent = core->dev;
	ret = misc_register(&gk_misc);
	if (ret) {
		dev_err(core->dev, "gamekey: misc_register failed %d\n", ret);
		g_core = NULL;
		return ret;
	}

	pr_info("gamekey: probe finished ok (input=%s, /dev/gamekey)\n", GK_NAME);
	return 0;
}

static int gk_remove(struct platform_device *pdev)
{
	g_core = NULL;
	misc_deregister(&gk_misc);
	return 0;
}

static const struct of_device_id gk_of_match[] = {
	{ .compatible = "xm,gamekey" },
	{ }
};
MODULE_DEVICE_TABLE(of, gk_of_match);

static struct platform_driver gk_driver = {
	.driver = {
		.name = "gamekey",
		.of_match_table = gk_of_match,
	},
	.probe = gk_probe,
	.remove = gk_remove,
};
module_platform_driver(gk_driver);

MODULE_DESCRIPTION("Redmi K40 Gaming shoulder keys / hall sensors (6.6 port of mi_gamekey)");
MODULE_LICENSE("GPL");
