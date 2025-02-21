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
#ifndef ROCKCHIP_RVCAM_V4L2_SUB_DEVICE_H
#define ROCKCHIP_RVCAM_V4L2_SUB_DEVICE_H

#include <linux/videodev2.h>
#include <rvcam/base/error.h>
#include <rvcam/base/export.h>
#include <rvcam/base/unique_fd.h>
#include <rvcam/v4l2/v4l2_device.h>

#include <string>

#include <linux/v4l2-subdev.h>

namespace rockchip {
namespace rvcam {

struct RVCAM_EXPORT V4l2SubdevFormat {
    uint32_t width;
    uint32_t height;
    uint32_t mbus_code;
};

class RVCAM_EXPORT V4l2SubDevice : public V4l2Device {
public:
    explicit V4l2SubDevice(const std::string& dev_path);
    ~V4l2SubDevice() = default;

    int QueryCap();

    int GetFormat(uint32_t pad, V4l2SubdevFormat& format);
    int SetFormat(uint32_t pad, const V4l2SubdevFormat& format);
    int SetSelection(uint32_t pad, uint32_t target, const V4l2Rect& rect);
    int GetSelection(uint32_t pad, uint32_t target, V4l2Rect& rect);
    int GetFrameIntervals(uint32_t pad, uint32_t* numerator, uint32_t* denominator);
    int SetFrameIntervals(uint32_t pad, uint32_t numerator, uint32_t denominator);
    int EnumMbusCode(uint32_t pad, std::vector<uint32_t>* codes);
    int EnumFrameSize(uint32_t pad, uint32_t code, std::vector<V4l2FrameSizeRange>* ranges);
    std::vector<std::pair<uint32_t, uint32_t>> EnumFrameInterval(uint32_t pad, uint32_t code,
                                                                 uint32_t width, uint32_t height);

private:
    V4l2SubDevice(const V4l2SubDevice&) = delete;
    V4l2SubDevice& operator=(const V4l2SubDevice&) = delete;
};

}  // namespace rvcam
}  // namespace rockchip

#endif  // ROCKCHIP_RVCAM_V4L2_SUB_DEVICE_H
