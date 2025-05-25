# Selinux policies for the Automotive HAL3 implementation
BOARD_VENDOR_SEPOLICY_DIRS += hardware/rockchip/rvcam/hal/provider/aidl/sepolicy
ifeq ($(strip $(BOARD_ROCKCHIP_VEHICLE_MOS)),true)
	BOARD_VENDOR_SEPOLICY_DIRS += hardware/rockchip/rvcam/hal/provider/aidl/sepolicy_mos_ext
endif