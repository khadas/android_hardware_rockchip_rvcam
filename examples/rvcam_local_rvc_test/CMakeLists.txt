#
# Copyright (C) 2019-2025 Rockchip Electronics Co., Ltd. All Rights Reserved.
#
# This source code is protected under international copyright law.  All rights
# reserved and protected by the copyright holders.
# This file is confidential and only available to authorized individuals with the
# permission of the copyright holders.  If you encounter this file and do not have
# permission, please contact the copyright holders and delete this file.
#

add_executable(rvcam_local_rvc_test
    rvcam_local_rvc_test.cc
    )
target_link_libraries(rvcam_local_rvc_test
    PUBLIC
    liberpc::liberpc
    libdrm::libdrm
    tinyxml2::tinyxml2
    rvcam_remote
    rvcam
    rvcam_headers
    rvcam_api_headers)
target_include_directories(rvcam_local_rvc_test
    PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}>
    )
install(TARGETS rvcam_local_rvc_test RUNTIME DESTINATION bin)
