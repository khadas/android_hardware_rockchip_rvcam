/*
 *
 * Copyright (C) 2019-2024 Rockchip Electronics Co., Ltd. All Rights Reserved.
 *
 * This source code is protected under international copyright law.  All rights
 * reserved and protected by the copyright holders.
 * This file is confidential and only available to authorized individuals with the
 * permission of the copyright holders.  If you encounter this file and do not have
 * permission, please contact the copyright holders and delete this file.
 *
 */
#include <linux/version.h>

#if LINUX_VERSION_MAJOR != 4 && LINUX_VERSION_SUBLEVEL != 19
#error "Compiled with kernel version v" ##LINUX_VERSION_MAJOR "." ##LINUX_VERSION_SUBLEVEL
#endif

int main() {
    return 0;
}
