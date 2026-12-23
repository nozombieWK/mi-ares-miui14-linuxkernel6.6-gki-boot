// SPDX-License-Identifier: GPL-2.0
// R-CAM1: provider-only camera main clock provider for the stock ares 4.14 DT.
#include <linux/clk-provider.h>
#include <linux/module.h>
#include <linux/platform_device.h>
#include <linux/of.h>
#include <linux/slab.h>

#include "clk-mtk.h"
#include "clk-gate.h"

#include <dt-bindings/clock/mt6893-clk.h>

#define INV_OFS -1

static const struct mtk_gate_regs cam_m_cg_regs = {
	.set_ofs = 0x4,
	.clr_ofs = 0x8,
	.sta_ofs = 0x0,
};

#define GATE_CAM_M(_id, _name, _parent, _shift) { \
	.id = _id, \
	.name = _name, \
	.parent_name = _parent, \
	.regs = &cam_m_cg_regs, \
	.shift = _shift, \
	.ops = &mtk_clk_gate_ops_setclr, \
}

/* R-CAM1: gates registered at the legacy 4.14 mt6885-clk.h clock IDs used by
 * the stock ares DT:
 *   id 1  CAMSYS_MAIN_LARB13_CGPDN  (hw shift 0)
 *   id 2  CAMSYS_MAIN_LARBX_CGPDN   (not in 4.14 gate table -> left NULL)
 *   id 3  CAMSYS_MAIN_DFP_VAD_CGPDN (shift 1)
 *   id 4  CAMSYS_MAIN_CAM_CGPDN     (shift 6)
 *   id 5  CAMSYS_MAIN_CAMTG_CGPDN   (shift 7)
 *   id 6  CAMSYS_MAIN_LARB14_CGPDN  (shift 2)
 *   id 7  CAMSYS_MAIN_LARB15_CGPDN  (shift 3)
 *   id 8  CAMSYS_MAIN_SENINF_CGPDN  (shift 8)
 *   id 9..12 CAMSYS_MAIN_CAMSV0..3_CGPDN (shift 9..12)
 *   id 13 CAMSYS_MAIN_CCU0_CGPDN (shift 13)
 *   id 14 CAMSYS_MAIN_CCU1_CGPDN (shift 14)
 *   id 15/16 CAMSYS_MAIN_MRAW0/1_CGPDN (shift 15/16)
 *   id 17 CAMSYS_MAIN_FAKE_ENG_CGPDN (shift 17)
 * The 4.14 DT camsys node's clocks list references exactly these legacy ids.
 */
static const struct mtk_gate cam_m_clks[] = {
	GATE_CAM_M(1,  "cam_m_larb13",  "cam_ck", 0),
	GATE_CAM_M(3,  "cam_m_dfp_vad", "cam_ck", 1),
	GATE_CAM_M(6,  "cam_m_larb14",  "cam_ck", 2),
	GATE_CAM_M(7,  "cam_m_larb15",  "cam_ck", 3),
	GATE_CAM_M(4,  "cam_m_cam",     "cam_ck", 6),
	GATE_CAM_M(5,  "cam_m_camtg",   "cam_ck", 7),
	GATE_CAM_M(8,  "cam_m_seninf",  "cam_ck", 8),
	GATE_CAM_M(9,  "cam_m_camsv0",  "cam_ck", 9),
	GATE_CAM_M(10, "cam_m_camsv1",  "cam_ck", 10),
	GATE_CAM_M(11, "cam_m_camsv2",  "cam_ck", 11),
	GATE_CAM_M(12, "cam_m_camsv3",  "cam_ck", 12),
	GATE_CAM_M(13, "cam_m_ccu0",    "cam_ck", 13),
	GATE_CAM_M(14, "cam_m_ccu1",    "cam_ck", 14),
	GATE_CAM_M(15, "cam_m_mraw0",   "cam_ck", 15),
	GATE_CAM_M(16, "cam_m_mraw1",   "cam_ck", 16),
	GATE_CAM_M(17, "cam_m_fake_eng","cam_ck", 17),
};

static int __init clk_mt6893_cam_m_init(void)
{
	struct device_node *node;
	struct clk_onecell_data *clk_data;
	int r;

	/* R-CAM1: node is "camisp_legacy@1a000000" in the patched ares DT;
	 * fall back to the upstream 6.6 name for reference builds. */
	node = of_find_compatible_node(NULL, NULL, "mediatek,camisp_legacy");
	if (!node)
		node = of_find_compatible_node(NULL, NULL, "mediatek,mt6893-camsys_main");
	if (!node) {
		pr_err("clk-mt6893-cam_m: R-CAM1 camsys node not found\n");
		return -ENODEV;
	}
	clk_data = mtk_alloc_clk_data(18);
	if (!clk_data) {
		of_node_put(node);
		return -ENOMEM;
	}
	mtk_clk_register_gates_with_dev(node, cam_m_clks,
			ARRAY_SIZE(cam_m_clks), clk_data, NULL);
	r = of_clk_add_provider(node, of_clk_src_onecell_get, clk_data);
	if (r)
		pr_err("%s(): R-CAM1 could not register clock provider: %d\n",
		       __func__, r);
	else
		pr_info("clk-mt6893-cam_m: R-CAM1 registered %zu gates at legacy 4.14 ids\n",
			ARRAY_SIZE(cam_m_clks));
	of_node_put(node);
	return r;
}

static void __exit clk_mt6893_cam_m_exit(void)
{
}

module_init(clk_mt6893_cam_m_init);
module_exit(clk_mt6893_cam_m_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("R-CAM1 legacy-id camera main clock provider");
