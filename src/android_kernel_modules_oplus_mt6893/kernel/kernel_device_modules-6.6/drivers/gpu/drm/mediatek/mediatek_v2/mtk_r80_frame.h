/* SPDX-License-Identifier: GPL-2.0 */
#ifndef _MTK_R80_FRAME_H
#define _MTK_R80_FRAME_H

#include <linux/types.h>

struct cmdq_pkt;
struct drm_crtc;
struct mtk_ddp_comp;
struct mtk_plane_state;

void r80_debug_init(void);
void r80_debug_exit(void);
void r80_frame_begin(struct drm_crtc *crtc, struct cmdq_pkt *pkt);
void r80_frame_end(struct drm_crtc *crtc, struct cmdq_pkt *pkt, bool submitted);
void r80_ovl_mask(struct mtk_ddp_comp *comp, struct cmdq_pkt *pkt,
		  unsigned int slot, unsigned int ext, bool enable, bool all);
void r80_ovl_plane(struct mtk_ddp_comp *comp, struct cmdq_pkt *pkt,
		   const struct mtk_plane_state *s, unsigned int idx,
		   u32 con, bool const_blend, bool legacy_alpha, bool rejected);
void r80_idle_wake(struct drm_crtc *crtc);
void r80_crtc_enable(struct drm_crtc *crtc);
void r80_ovl_underflow(struct mtk_ddp_comp *comp);
void r80_cmdq_timeout(struct drm_crtc *crtc);

#endif
