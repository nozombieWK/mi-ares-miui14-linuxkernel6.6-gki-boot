// SPDX-License-Identifier: GPL-2.0
/* KM2: minimal stubs for the 7 Trustonic MobiCore APIs that the MTK
 * rpmb-mtk.ko imports (compiled in because CONFIG_TRUSTONIC_TEE_SUPPORT=m).
 * ares uses Mitee/OP-TEE (tee_type=1), never the Trustonic RPMB DCI paths;
 * rpmb-mtk's UFS ioctl path does not call any of these.  Prototypes come from
 * the real mobicore_driver_api.h so genksyms CRCs match mcDrvModule. */
#include <linux/module.h>
#include <linux/types.h>
#include "mobicore_driver_api.h"

static inline enum mc_result km2_no(void) { return MC_DRV_ERR_NOT_IMPLEMENTED; }

enum mc_result mc_open_device(u32 device_id) { return km2_no(); }
EXPORT_SYMBOL(mc_open_device);

enum mc_result mc_close_device(u32 device_id) { return km2_no(); }
EXPORT_SYMBOL(mc_close_device);

enum mc_result mc_open_session(struct mc_session_handle *session,
			       const struct mc_uuid_t *uuid, u8 *tci, u32 tci_len)
{
	return km2_no();
}
EXPORT_SYMBOL(mc_open_session);

enum mc_result mc_notify(struct mc_session_handle *session) { return km2_no(); }
EXPORT_SYMBOL(mc_notify);

enum mc_result mc_wait_notification(struct mc_session_handle *session, s32 timeout)
{
	return km2_no();
}
EXPORT_SYMBOL(mc_wait_notification);

enum mc_result mc_malloc_wsm(u32 device_id, u32 align, u32 len, u8 **wsm, u32 wsm_flags)
{
	return km2_no();
}
EXPORT_SYMBOL(mc_malloc_wsm);

enum mc_result mc_free_wsm(u32 device_id, u8 *wsm) { return km2_no(); }
EXPORT_SYMBOL(mc_free_wsm);

MODULE_DESCRIPTION("KM2 Trustonic mc_* no-op stubs for rpmb-mtk on Mitee");
MODULE_LICENSE("GPL");
