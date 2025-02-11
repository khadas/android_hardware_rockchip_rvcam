/*
 *
 * Copyright (C) 2019-2023 Rockchip Electronics Co., Ltd. All Rights Reserved.
 *
 * This source code is protected under international copyright law.  All rights
 * reserved and protected by the copyright holders.
 * This file is confidential and only available to authorized individuals with the
 * permission of the copyright holders.  If you encounter this file and do not have
 * permission, please contact the copyright holders and delete this file.
 *
 */
#ifndef ROCKCHIP_RVCAM_ERROR_H_
#define ROCKCHIP_RVCAM_ERROR_H_

#include <rvcam/base/export.h>

#include <string>

// Error values are negative.
enum Error {
    // No error. Change NetError.template after changing value.
    OK = 0,

#define RVCAM_ERROR(label, value) ERR_##label = value,
#include <rvcam/base/error_list.h>
#undef RVCAM_ERROR
};

// Returns a textual representation of the error code for logging purposes.
RVCAM_EXPORT std::string ErrorToString(int error);

// Same as above, but leaves off the leading "net::".
RVCAM_EXPORT std::string ErrorToShortString(int error);

RVCAM_EXPORT Error MapSystemError(int os_error);

#endif  // ROCKCHIP_RVCAM_ERROR_H_
