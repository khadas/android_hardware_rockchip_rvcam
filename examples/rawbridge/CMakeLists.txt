#
# Copyright (C) 2019-2024 Rockchip Electronics Co., Ltd. All Rights Reserved.
#
# This source code is protected under international copyright law.  All rights
# reserved and protected by the copyright holders.
# This file is confidential and only available to authorized individuals with the
# permission of the copyright holders.  If you encounter this file and do not have
# permission, please contact the copyright holders and delete this file.
#

add_executable(rawbridge rawbridge.cc)
target_link_libraries(rawbridge
    PUBLIC
    Threads::Threads
    tinyxml2::tinyxml2
    rvcam
    rvcam_headers
    )
