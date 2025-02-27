#
# Copyright (C) 2019-2025 Rockchip Electronics Co., Ltd. All Rights Reserved.
#
# This source code is protected under international copyright law.  All rights
# reserved and protected by the copyright holders.
# This file is confidential and only available to authorized individuals with the
# permission of the copyright holders.  If you encounter this file and do not have
# permission, please contact the copyright holders and delete this file.
#
# Create an INTERFACE library to export component header files
add_library(rvcam_api_headers INTERFACE)

# Add include directories to the interface library
target_include_directories(rvcam_api_headers INTERFACE
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:include>
)

# Install the interface library
install(TARGETS rvcam_api_headers
    EXPORT rvcam_api_headers
    INCLUDES DESTINATION include
)
