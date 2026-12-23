# SPDX-License-Identifier: GPL-2.0
# R-CAM3: ported from 4.14 ares kernel
IMGSENSOR_SUBDRV_OBJ := \
	$(subdrv-rpath)/ov16a1qofilmmipiraw_Sensor.o

ifneq (,$(filter $(CONFIG_MTK_IMGSENSOR), m y))
imgsensor_isp6s-objs += $(IMGSENSOR_SUBDRV_OBJ)
endif
