#
# Copyright (C) 2019-2025 Rockchip Electronics Co., Ltd. All Rights Reserved.
#
# This source code is protected under international copyright law.  All rights
# reserved and protected by the copyright holders.
# This file is confidential and only available to authorized individuals with the
# permission of the copyright holders.  If you encounter this file and do not have
# permission, please contact the copyright holders and delete this file.
#

install(FILES lib/librvcam.so DESTINATION lib)
install(FILES lib/librvcam_core.so DESTINATION lib)
install(FILES lib/librvcam_remote.so DESTINATION lib)

install(PROGRAMS bin/rvcam_remote_server DESTINATION bin)
