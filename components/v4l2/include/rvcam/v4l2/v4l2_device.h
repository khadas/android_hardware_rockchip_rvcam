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
#ifndef ROCKCHIP_RVCAM_V4L2_DEVICE_H
#define ROCKCHIP_RVCAM_V4L2_DEVICE_H

#include <linux/videodev2.h>
#include <rvcam/base/error.h>
#include <rvcam/base/export.h>
#include <rvcam/base/unique_fd.h>
#include <rvcam/v4l2/v4l2_buffer.h>

#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace rockchip {
namespace rvcam {

struct V4l2Rect {
    unsigned int left;
    unsigned int top;
    unsigned int width;
    unsigned int height;
};

struct V4l2FrameSizeRange {
    unsigned int min_width;
    unsigned int min_height;
    unsigned int max_width;
    unsigned int max_height;
    unsigned int step_width;
    unsigned int step_height;
};

struct V4l2Capability : public v4l2_capability {};

struct V4l2Event : public v4l2_event {};

struct V4l2EventSubscription : public v4l2_event_subscription {};

class RVCAM_EXPORT V4l2Device {
public:
    explicit V4l2Device(const std::string& dev_path);
    ~V4l2Device() = default;

    int Open(bool block = true);
    void Close();
    int QueryCap();
    // TODO(Cody): Add Ctrl API
    void SetCtrl();
    void GetCtrl();

    int SubscribeEvent(V4l2EventSubscription& sub);
    int UnSubscribeEvent(V4l2EventSubscription& sub);
    int DequeEvent(V4l2Event& ev);

    std::string DeviceNode() const { return dev_node_; }

    int IoCtl(uint32_t request, void* argp);

    int Fd() const { return fd_.Get(); }

protected:
    UniqueFd fd_{-1};

private:
    V4l2Device(const V4l2Device&) = delete;
    V4l2Device& operator=(const V4l2Device&) = delete;

    const std::string dev_node_{""};
};

}  // namespace rvcam
}  // namespace rockchip

#endif  // ROCKCHIP_RVCAM_V4L2_DEVICE_H
