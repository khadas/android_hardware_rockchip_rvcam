BOARD_VENDOR_SEPOLICY_DIRS += hardware/rockchip/rvcam/examples/rvcam_remote_rvc_test/sepolicy
ifeq ($(strip $(BOARD_ROCKCHIP_VEHICLE_MOS)),true)
	BOARD_VENDOR_SEPOLICY_DIRS += hardware/rockchip/rvcam/examples/rvcam_remote_rvc_test/sepolicy_mos_ext
endif
