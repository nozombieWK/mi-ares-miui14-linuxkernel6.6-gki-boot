// SPDX-License-Identifier: GPL-2.0
// R-CAM1: provider-only camera clock provider for the stock ares 4.14 DT.
// (based on MediaTek clk-mt6893-cam_rb.c; legacy 4.14 CAMSYS_RAWRB ids)
#include <linux/clk-provider.h>
#include <linux/module.h>
#include <linux/platform_device.h>
#include <linux/of.h>
#include <linux/slab.h>

#include "clk-mtk.h"
#include "clk-gate.h"

#include <dt-bindings/clock/mt6893-clk.h>

#define INV_OFS -1

static const struct mtk_gate_regs cam_rb_cg_regs = {
	.set_ofs = 0x4,
	.clr_ofs = 0x8,
	.sta_ofs = 0x0,
};

#define GATE_CAM_RB(_id, _name, _parent, _shift) { \
	.id = _id, \
	.name = _name, \
	.parent_name = _parent, \
	.regs = &cam_rb_cg_regs, \
	.shift = _shift, \
	.ops = &mtk_clk_gate_ops_setclr, \
}

/* R-CAM1: gates registered at the legacy (4.14 mt6885-clk.h) clock IDs:
 *   CAMSYS_RAWx_LARBX_CGPDN = 1  (hw shift 0, larbx gate)
 *   CAMSYS_RAWx_CAM_CGPDN   = 2  (hw shift 1)
 *   CAMSYS_RAWx_CAMTG_CGPDN = 3  (hw shift 2)
 * (6.6 had 0/1/2; 4.14's larbx entry was GATE_DUMMY, kept the real gate ops.)
 */
static const struct mtk_gate cam_rb_clks[] = {
	GATE_CAM_RB(1, "cam_rb_larbx", "cam_ck", 0),
	GATE_CAM_RB(2, "cam_rb_cam", "cam_ck", 1),
	GATE_CAM_RB(3, "cam_rb_camtg", "cam_ck", 2),
};

static int __init clk_mt6893_cam_rb_init(void)
{
	struct device_node *node;
	struct clk_onecell_data *clk_data;
	int r;

	node = of_find_compatible_node(NULL, NULL, "mediatek,camsys_rawb_legacy");
	if (!node)
		node = of_find_compatible_node(NULL, NULL, "mediatek,mt6893-camsys_rawb");
	if (!node) {
		pr_err("clk-mt6893-cam_rb: R-CAM1 node not found\n");
		return -ENODEV;
	}
	clk_data = mtk_alloc_clk_data(4);
	if (!clk_data) {
		of_node_put(node);
		return -ENOMEM;
	}
	mtk_clk_register_gates_with_dev(node, cam_rb_clks,
			ARRAY_SIZE(cam_rb_clks), clk_data, NULL);
	r = of_clk_add_provider(node, of_clk_src_onecell_get, clk_data);
	if (r)
		pr_err("%s(): R-CAM1 could not register clock provider: %d\n",
		       __func__, r);
	else
		pr_info("clk-mt6893-cam_rb: R-CAM1 registered %zu gates at legacy 4.14 ids\n",
			ARRAY_SIZE(cam_rb_clks));
	of_node_put(node);
	return r;
}

static void __exit clk_mt6893_cam_rb_exit(void)
{
}

module_init(clk_mt6893_cam_rb_init);
module_exit(clk_mt6893_cam_rb_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("R-CAM1 legacy-id camera rb clock provider");
