# Selinux policies for the RVCAM HAL implementation
BOARD_VENDOR_SEPOLICY_DIRS += hardware/rockchip/rvcam/hal/capnproto/rvcam/sepolicy
ifeq ($(strip $(BOARD_ROCKCHIP_VEHICLE_MOS)),true)
	BOARD_VENDOR_SEPOLICY_DIRS += hardware/rockchip/rvcam/hal/capnproto/rvcam/sepolicy_mos_ext/
endif