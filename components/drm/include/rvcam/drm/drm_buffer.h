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
#ifndef ROCKCHIP_RVCAM_DRM_BUFFER_H
#define ROCKCHIP_RVCAM_DRM_BUFFER_H

#include "drm_device.h"

#include <drm/drm_fourcc.h>
#include <rvcam/base/export.h>

#include <atomic>
#include <map>
#include <memory>

namespace rockchip {
namespace rvcam {

struct DrmDumbObject;

class DrmDumbBuffer {
public:
    enum class Type {
        kDumb,
        kGem,
    };

    DrmDumbBuffer() = delete;
    DrmDumbBuffer(const DrmDumbBuffer&) = delete;
    DrmDumbBuffer& operator=(const DrmDumbBuffer&) = delete;
    DrmDumbBuffer(const std::shared_ptr<DrmDevice>& dev, DrmDumbObject& dumb);
    DrmDumbBuffer(const std::shared_ptr<DrmDevice>& dev, int fd, size_t size);
    virtual ~DrmDumbBuffer();

    int Fd() const;
    uint32_t Fourcc() const;
    uint32_t Height() const;
    uint32_t Width() const;
    uint32_t Pitch() const;
    uint32_t Depth() const;
    uint32_t Bpp() const;
    uint32_t Offset() const;
    size_t MemSize() const;

    std::shared_ptr<DrmDevice> GetDevice();

    uint8_t* Map();
    bool UnMap();

private:
    std::weak_ptr<DrmDevice> drm_device_ = {};
    DrmDumbObject dumb_object_ = {};
    UniqueFd fd_{-1};
    std::atomic<uint32_t> map_count_ = {0};
    Type type_ = {Type::kDumb};
};

class DrmFrameBuffer;

typedef std::unique_ptr<DrmFrameBuffer> ScopedDrmFrameBuffer;

class DrmFrameBuffer {
public:
    struct Plane {
        uint32_t handle;
    };

    virtual ~DrmFrameBuffer();

    uint32_t id() const;

    static ScopedDrmFrameBuffer CreateFrom(const DrmDumbBuffer& dumb);

private:
    friend class DrmDevice;

    DrmFrameBuffer(const std::shared_ptr<DrmDevice>& device, uint32_t id);

    std::weak_ptr<DrmDevice> device_;
    std::map<int, Plane> planes_;
    uint32_t id_;
};

}  // namespace rvcam
}  // namespace rockchip

#endif
