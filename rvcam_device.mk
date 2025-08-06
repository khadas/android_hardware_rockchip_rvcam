# Rockchip Vehicle Camera Packages
ifeq ($(strip $(BOARD_CAMERA_SUPPORT_AUTOMOTIVE)), true)

ifeq ($(strip $(PRODUCT_KERNEL_VERSION)), 6.1)
    SOONG_CONFIG_rvcam_kernel_version := v6_1
endif

ifeq ($(strip $(PRODUCT_KERNEL_VERSION)), 5.10)
    SOONG_CONFIG_rvcam_kernel_version := v5_10
endif

ifeq ($(strip $(PRODUCT_KERNEL_VERSION)), 4.19)
    SOONG_CONFIG_rvcam_kernel_version := v4_19
endif

ifeq ($(strip $(TARGET_BOARD_PLATFORM)),rk3588)
    SOONG_CONFIG_rvcam_soc:= rk3588
endif

ifeq ($(strip $(TARGET_BOARD_PLATFORM)),rk3576)
    SOONG_CONFIG_rvcam_soc:= rk3576
endif

ifeq ($(strip $(TARGET_BOARD_PLATFORM)),rk3568)
    SOONG_CONFIG_rvcam_soc:= rk3568
endif

ifeq ($(strip $(BOARD_ROCKCHIP_VEHICLE_MOS)),true)
    SOONG_CONFIG_rvcam_is_mos := true
else
    SOONG_CONFIG_rvcam_is_mos := false
endif

# RVCAM middleware packages
ifeq (1, $(strip $(shell expr $(PLATFORM_VERSION) \>= 14)))
PRODUCT_COPY_FILES += \
    $(LOCAL_PATH)/init.rvcam.u.rc:$(TARGET_COPY_OUT_VENDOR)/etc/init/hw/init.rvcam.rc
else
PRODUCT_COPY_FILES += \
    $(LOCAL_PATH)/init.rvcam.s.rc:$(TARGET_COPY_OUT_VENDOR)/etc/init/hw/init.rvcam.rc
endif

PRODUCT_COPY_FILES += \
    $(LOCAL_PATH)/ueventd.rvcam.rc:$(TARGET_COPY_OUT_VENDOR)/etc/ueventd.rvcam.rc \
    $(LOCAL_PATH)/components/config/xml/rvcam_config.xml:$(TARGET_COPY_OUT_VENDOR)/etc/rvcam_config.xml

PRODUCT_PACKAGES += \
    vendor.rockchip.automotive.camera.rvcam@1.0 \
    vendor.rockchip.automotive.camera.rvcam@1.0-service \
    librvcam_client@1.0

PRODUCT_PRODUCT_PROPERTIES += persist.vendor.rockchip.rvcam.loglevel=1

include hardware/rockchip/rvcam/hal/hidl/rvcam/server/sepolicy.mk

# Capnproto packages
include hardware/rockchip/rvcam/hal/capnproto/rvcam/sepolicy.mk
PRODUCT_PACKAGES += \
    librvcam_client \
    libcapnproto \
    rvcam_server

# RVCAM wrapper for multi-system
PRODUCT_PACKAGES += \
    librvcam_wrapper

ifeq ($(strip $(BOARD_ROCKCHIP_VEHICLE_MOS)),true)
    PRODUCT_PROPERTY_OVERRIDES += persist.vendor.rockchip.rvcam.wrapper.version=remote
    PRODUCT_PACKAGES += librvcam_remote
else
    PRODUCT_PROPERTY_OVERRIDES += persist.vendor.rockchip.rvcam.wrapper.version=hidl
endif

# EVS packages
ifeq ($(strip $(SOONG_CONFIG_rvcam_has_evs)), true)

ifeq (1, $(strip $(shell expr $(PLATFORM_VERSION) \>= 14)))
LOCAL_EVS_PROPERTIES ?= persist.automotive.evs.mode=1
PRODUCT_PRODUCT_PROPERTIES += $(LOCAL_EVS_PROPERTIES)
PRODUCT_PACKAGES += \
    evs_app \
    evsmanagerd \
    android.hardware.automotive.evs-rvcam \
    cardisplayproxyd

PRODUCT_COPY_FILES += \
    $(LOCAL_PATH)/hal/evs/app/config.json:$(TARGET_COPY_OUT_VENDOR)/etc/automotive/evs/config_override.json \
    $(LOCAL_PATH)/hal/evs/app/evs_configuration_override.xml:$(TARGET_COPY_OUT_VENDOR)/etc/automotive/evs/evs_configuration_override.xml
include hardware/rockchip/rvcam/hal/evs/aidl/sepolicy.mk

else
LOCAL_EVS_PROPERTIES ?= persist.automotive.evs.mode=1
PRODUCT_PRODUCT_PROPERTIES += $(LOCAL_EVS_PROPERTIES)
PRODUCT_PACKAGES += \
    evs_app \
    android.hardware.automotive.evs@1.1-rvcam \
    android.frameworks.automotive.display@1.0-service

PRODUCT_COPY_FILES += \
    $(LOCAL_PATH)/hal/evs/app/evs_app_config.json:$(TARGET_COPY_OUT_SYSTEM)/etc/automotive/evs/config_override.json \
    $(LOCAL_PATH)/hal/evs/app/evs_configuration_override.xml:$(TARGET_COPY_OUT_VENDOR)/etc/automotive/evs/evs_configuration/evs_configuration_override.xml

include hardware/rockchip/rvcam/hal/evs/1.1/sepolicy/evsdriver.mk

endif

endif

include packages/services/Car/cpp/evs/apps/sepolicy/evsapp.mk

# Camera HAL3 packages
ifeq ($(strip $(SOONG_CONFIG_rvcam_has_hal3)), true)

ifeq (1, $(strip $(shell expr $(PLATFORM_VERSION) \>= 14)))
PRODUCT_PACKAGES += \
    android.hardware.camera.provider-V1-automotive-impl \
    android.hardware.camera.provider-V1-automotive-service

include hardware/rockchip/rvcam/hal/provider/aidl/sepolicy.mk

else
PRODUCT_PACKAGES += \
    android.hardware.camera.provider@2.4-impl-automotive \
    android.hardware.camera.provider@2.4-automotive-service

include hardware/rockchip/rvcam/hal/provider/2.4/sepolicy.mk

endif

endif

# VHAL pacakges
ifeq ($(strip $(SOONG_CONFIG_rvcam_has_vhal)), true)
ifeq (1, $(strip $(shell expr $(PLATFORM_VERSION) \>= 14)))
PRODUCT_PACKAGES += \
    android.hardware.automotive.vehicle@V1-rvcam-service

include hardware/rockchip/rvcam/hal/vehicle/aidl/sepolicy/vhal.mk
else
PRODUCT_PACKAGES += \
    android.hardware.automotive.vehicle@2.0-rvcam-service

include hardware/rockchip/rvcam/hal/vehicle/2.0/sepolicy/vhal.mk
endif
ifeq ($(strip $(BOARD_ROCKCHIP_VEHICLE_MOS)),true)
#BOARD_VENDOR_KERNEL_MODULES += hardware/rockchip/rvcam/drivers/prebuilts/$(PRODUCT_KERNEL_VERSION)/vehicle-
#core.ko
#BOARD_VENDOR_KERNEL_MODULES += hardware/rockchip/rvcam/drivers/prebuilts/$(PRODUCT_KERNEL_VERSION)/vehicle-
#dummy-hw.ko
endif
endif

# RVCAM remote rvc test
ifeq ($(strip $(SOONG_CONFIG_rvcam_has_rvc)), true)
ifeq ($(strip $(BOARD_ROCKCHIP_VEHICLE_MOS)),true)
PRODUCT_COPY_FILES += \
    $(LOCAL_PATH)/examples/rvcam_remote_rvc_test/init.rvcam_remote_rvc_test.rc:$(TARGET_COPY_OUT_VENDOR)/etc/init/init.rvcam_remote_rvc_test.rc
PRODUCT_PACKAGES += \
    rvcam_remote_rvc_test
include hardware/rockchip/rvcam/examples/rvcam_remote_rvc_test/sepolicy.mk
else
PRODUCT_COPY_FILES += \
    $(LOCAL_PATH)/examples/v4l2_drm_rvc/init.v4l2_drm_rvc.rc:$(TARGET_COPY_OUT_VENDOR)/etc/init/init.v4l2_drm_rvc.rc
PRODUCT_PACKAGES += \
    v4l2_drm_rvc
include hardware/rockchip/rvcam/examples/v4l2_drm_rvc/sepolicy.mk
endif
endif

endif
