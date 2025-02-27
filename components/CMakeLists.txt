#
# Copyright (C) 2019-2025 Rockchip Electronics Co., Ltd. All Rights Reserved.
#
# This source code is protected under international copyright law.  All rights
# reserved and protected by the copyright holders.
# This file is confidential and only available to authorized individuals with the
# permission of the copyright holders.  If you encounter this file and do not have
# permission, please contact the copyright holders and delete this file.
#

add_subdirectory(config)

# Create an INTERFACE library to export component header files
add_library(rvcam_headers INTERFACE)

# Add include directories to the interface library
target_include_directories(rvcam_headers INTERFACE
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/base/include>
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/buf/include>
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/imgproc/include>
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/v4l2/include>
    $<INSTALL_INTERFACE:include>
)

# Add DRM headers if available
if (libdrm_FOUND)
    target_include_directories(rvcam_headers INTERFACE
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/drm/include>
    )
endif()

# Install the interface library
install(TARGETS rvcam_headers
    EXPORT rvcam_headers
    INCLUDES DESTINATION include
)
