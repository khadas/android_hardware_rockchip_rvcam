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
#ifndef ROCKCHIP_RVCAM_V4L2_FORMAT_H
#define ROCKCHIP_RVCAM_V4L2_FORMAT_H

#include <rvcam/base/export.h>

#include <cstdint>
#include <string>

namespace rockchip {
namespace rvcam {

class RVCAM_EXPORT V4l2PixelFormat {
public:
    V4l2PixelFormat() = default;

    explicit V4l2PixelFormat(uint32_t fourcc) : fourcc_(fourcc) {}

    bool IsValid() const;
    std::string ToString() const;
    uint32_t Fourcc() const;

    static V4l2PixelFormat FromString(std::string fourcc_str);

private:
    uint32_t fourcc_{0};
};

std::ostream& operator<<(std::ostream os, const V4l2PixelFormat& vf);

}  // namespace rvcam
}  // namespace rockchip

#endif  // ROCKCHIP_RVCAM_V4L2_FORMAT_H
