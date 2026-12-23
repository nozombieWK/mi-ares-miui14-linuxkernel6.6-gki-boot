# Out-of-tree build of the ported k10 (ares) panel driver for kernel-6.6.
obj-m += panel-k10-42-02-0a-dsc-cmd.o

K10D := $(srctree)/../kernel/kernel_device_modules-6.6
K10K := $(srctree)

ccflags-y += -DOPLUS_FEATURE_DISPLAY \
	-DOPLUS_FEATURE_DISPLAY_TEMP_COMPENSATION \
	-DOPLUS_FEATURE_DISPLAY_ONSCREENFINGERPRINT \
	-DOPLUS_FEATURE_DISPLAY_ADFR \
	-DOPLUS_FEATURE_DISPLAY_HPWM \
	-DOPLUS_FEATURE_DISPLAY_APOLLO \
	-DOPLUS_TRACKPOINT_REPORT

ccflags-y += -I$(K10D)/include \
	-I$(K10D)/include/uapi \
	-I$(K10D)/drivers/misc/mediatek/include \
	-I$(K10D)/drivers/misc/mediatek/include/mt-plat \
	-I$(K10D)/drivers/gpu/drm/mediatek/mediatek_v2 \
	-I$(K10D)/drivers/gpu/drm/mediatek/dpc \
	-I$(K10D)/drivers/gpu/drm/oplus \
	-I$(K10D)/drivers/gpu/drm/oplus/oplus_panel \
	-I$(K10D)/drivers/gpu/drm/oplus/bias \
	-I$(K10D)/drivers/misc/mediatek/mtk-interconnect \
	-I$(K10D)/drivers/misc/mediatek/slbc \
	-I$(K10D)/drivers/misc/mediatek/mmp \
	-I$(K10D)/drivers/misc/mediatek/cmdq/mailbox \
	-I$(K10D)/drivers/misc/mediatek/tinysys_scmi \
	-I$(K10D)/drivers/misc/mediatek/smi \
	-I$(K10D)/drivers/misc/mediatek/mmdvfs \
	-I$(K10D)/drivers/misc/mediatek/pmic \
	-I$(K10D)/drivers/misc/mediatek/iommu \
	-I$(K10D)/drivers/misc/mediatek/mminfra \
	-I$(K10K)/drivers/gpu/drm \
	-I$(K10K)/drivers/gpu/drm/display \
	-I$(K10D)/drivers/misc/mediatek/leds \
	-I$(K10D)/drivers/misc/mediatek/scp/include
