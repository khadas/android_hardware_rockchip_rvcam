# Selinux policies for the reference EVS HAL implementation
BOARD_VENDOR_SEPOLICY_DIRS += hardware/rockchip/rvcam/hal/evs/aidl/sepolicy/
ifeq ($(strip $(BOARD_ROCKCHIP_VEHICLE_MOS)),true)
	BOARD_VENDOR_SEPOLICY_DIRS += hardware/rockchip/rvcam/hal/evs/aidl/sepolicy_mos_ext/
endif