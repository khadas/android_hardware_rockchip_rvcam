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
#ifndef ROCKCHIP_RVCAM_V4L2_BUFFER_H
#define ROCKCHIP_RVCAM_V4L2_BUFFER_H

#include <linux/videodev2.h>
#include <rvcam/base/export.h>
#include <rvcam/base/unique_fd.h>

#include <stdint.h>

#include <array>
#include <atomic>
#include <memory>

namespace rockchip {
namespace rvcam {

class V4l2Device;

class RVCAM_EXPORT V4l2Buffer {
public:
    struct Plane {
        UniqueFd dma_fd{-1};
        void* addr{nullptr};
        size_t length{0};
    };

    V4l2Buffer(V4l2Device* dev, v4l2_buffer& buf);
    virtual ~V4l2Buffer();

    void* GetPtr(uint32_t plane = 0);
    size_t GetLength(uint32_t plane = 0);
    uint32_t GetMemType() const;
    uint32_t GetIndex() const;
    uint32_t GetSequence() const;
    uint64_t GetTimestamp() const;
    struct v4l2_buffer& GetBuffer();
    void SetBuffer(struct v4l2_buffer& buf);
    void SetDmaFd(int fd, uint32_t plane = 0);
    int GetDmaFd(uint32_t plane = 0) const;
    bool IsQueued() const;
    void SetQueued(bool queued);
    void SetMapAddr(void* start, size_t length, uint32_t plane = 0);

private:
    V4l2Buffer(const V4l2Buffer&) = delete;
    V4l2Buffer& operator=(const V4l2Buffer&) = delete;

    V4l2Device* dev_{nullptr};
    struct v4l2_buffer buf_ {};
    std::array<Plane, VIDEO_MAX_PLANES> planes_{};
    std::atomic<bool> queued_{false};
};

}  // namespace rvcam
}  // namespace rockchip

#endif  // ROCKCHIP_RVCAM_V4L2_BUFFER_H
