/*
 *
 * Copyright (C) 2019-2025 Rockchip Electronics Co., Ltd. All Rights Reserved.
 *
 * This source code is protected under international copyright law.  All rights
 * reserved and protected by the copyright holders.
 * This file is confidential and only available to authorized individuals with the
 * permission of the copyright holders.  If you encounter this file and do not have
 * permission, please contact the copyright holders and delete this file.
 *
 */
#ifndef ROCKCHIP_RVCAM_FRAME_BUFFER_H
#define ROCKCHIP_RVCAM_FRAME_BUFFER_H

#include "color_space.h"
#include "pixel_format.h"

#ifdef __ANDROID__
#include <cutils/native_handle.h>
#endif

#include <rvcam/base/export.h>
#include <rvcam/base/unique_fd.h>
#include <rvcam/drm/drm_buffer.h>

#include <stdint.h>

#include <array>
#include <memory>

namespace rockchip {
namespace rvcam {

class DmaBuffer;
class DrmDumbBuffer;
class FrameBufferAllocator;
class GrallocFrameBufferAllocator;
class V4l2FrameBufferAllocator;
class DrmFrameBufferAllocator;
class DmaFrameBufferAllocator;

/** Same as GRALLOC_USAGE_* with extentions for Rockchip RGA */
RVCAM_EXPORT enum class FrameBufferUsage : uint64_t {
    kSwReadNever = 0x00000000U,
    kSwReadRarely = 0x00000002U,
    kSwReadOften = 0x00000003U,
    kSwReadMask = 0x0000000FU,
    kSwWriteNever = 0x00000000U,
    kSwWriteRarely = 0x00000020U,
    kSwWriteOften = 0x00000030U,
    kSwWriteMask = 0x000000F0U,
    kHwTexture = 0x00000100U,
    kHwRender = 0x00000200U,
    kHw2d = 0x00000400U,
    kHwComposer = 0x00000800U,
    kHwFb = 0x00001000U,
    kExternalDisp = 0x00002000U,
    kProtected = 0x00004000U,
    kCursor = 0x00008000U,
    kHwVideoEncoder = 0x00010000U,
    kHwCameraWrite = 0x00020000U,
    kHwCameraRead = 0x00040000U,
    kHwCameraZsl = 0x00060000U,
    kHwCameraMask = 0x00060000U,
    kHwMask = 0x00071F00U,
    kRenderscript = 0x00100000U,
    kForeignBuffers = 0x00200000U,
    kHwImageEncoder = 0x08000000U,
    kAllocMask = ~(kForeignBuffers),
    kPrivate0 = (1ULL << 28),
    kPrivate1 = (1ULL << 29),
    kPrivate2 = (1ULL << 30),
    kPrivate3 = (1ULL << 31),
    kPrivateMask = 0xF0000000U,
    kAddrWithin4G = (1ULL << 56),
};

RVCAM_EXPORT enum class FrameBufferOwner {
    kNone,
    kSystem,
    kV4l2,
    kRga,
    kDrm,
    kGralloc,
    kDmaHeap,
};

RVCAM_EXPORT struct Rect {
    int x;
    int y;
    int width;
    int height;
};

RVCAM_EXPORT enum class Transform {
    kTransformNone = 0,
    kRotate90 = 1 << 0,
    kRotate180 = 1 << 1,
    kRotate270 = 1 << 2,
    kFlipH = 1 << 3,
    kFlipV = 1 << 4,
    kFlipHV = 1 << 5,
};

RVCAM_EXPORT enum class DmaHeap {
    kDmaHeapSystem = 0,
    kDmaHeapSystemUncached,
    kDmaHeapSystemDma32,
    kDmaHeapSystemDma32Uncached,
    kDmaHeapCma,
    kDmaHeapCmaUncached,
};

RVCAM_EXPORT struct FrameBufferInfo {
    FrameBufferOwner owner = {FrameBufferOwner::kNone};
    PixelFormat format = PixelFormat(uint32_t(FourccFormat::kFormatNV16));
    ColorSpace colorspace = ColorSpace::Rec709;
    Rect source_crop = {0, 0, 0, 0};
    Transform transform = {Transform::kTransformNone};
    DmaHeap heap = {DmaHeap::kDmaHeapSystem};
    uint32_t width = {0};
    uint32_t height = {0};
    uint32_t stride = {0};
    uint32_t size = {0};
    uint64_t flags = {0};
};

RVCAM_EXPORT struct FrameBufferPlane {
    UniqueFd fd{-1};
    size_t offset = {0};
    size_t length = {0};
};

RVCAM_EXPORT class FrameBuffer {
public:
    FrameBuffer(const FrameBufferInfo& info);
    virtual ~FrameBuffer();

    FrameBufferInfo info() const;
    FrameBufferPlane* plane(int id = 0) {
        if (id >= 4 || id < 0) return nullptr;
        return &planes_[id];
    }
    Rect sourceCrop() const;
    Transform transform() const;
    uint32_t width() const;
    uint32_t height() const;
    uint32_t stride() const;
    uint32_t fourcc() const;
    uint32_t size() const;
    uint64_t flags() const;
    uint64_t cookies() const;
    void SetCookies(uint64_t cookies);
    int fence() const;
    void SetFence(int fd);
    void SetSequence(uint32_t sequence);
    void SetTimestamp(uint64_t timestamp /* ns */);
    uint32_t sequence() const;
    uint64_t timestamp() const;

    bool Mapped() const { return vaddr_ != nullptr; }

    virtual void* Map() = 0;
    virtual int UnMap() = 0;

protected:
    FrameBufferInfo info_;
    UniqueFd fence_{-1};
    std::array<FrameBufferPlane, 4> planes_ = {};
    void* vaddr_{nullptr};
    uint64_t cookies_{UINT64_MAX};
    uint32_t sequence_{0};
    uint64_t timestamp_{0};
};

#ifdef __ANDROID__
struct native_handle_deleter {
    void operator()(native_handle_t* native_handle) {
        native_handle_close(native_handle);
        native_handle_delete(native_handle);
    }
};

typedef std::unique_ptr<native_handle_t, native_handle_deleter> ScopedNativeHandle;
#endif

class DmaFrameBuffer : public FrameBuffer {
public:
    DmaFrameBuffer(DmaFrameBufferAllocator* allocator, FrameBufferInfo& info, int fd);
    virtual ~DmaFrameBuffer();

    void* Map() override;
    int UnMap() override;

private:
    std::unique_ptr<DmaBuffer> buffer_object_;
};

#ifdef __ANDROID__
class GrallocFrameBuffer : public FrameBuffer {
public:
    virtual ~GrallocFrameBuffer();

    void* Map() override;
    int UnMap() override;

    buffer_handle_t GetNativeHandle() const { return handle_; }

protected:
    friend class GrallocFrameBufferAllocator;

    GrallocFrameBuffer(GrallocFrameBufferAllocator* allocator, FrameBufferInfo& info,
                       buffer_handle_t& handle);

private:
    GrallocFrameBufferAllocator* allocator_;

    buffer_handle_t handle_;
};
#endif

class V4l2FrameBuffer : public FrameBuffer {
public:
    virtual ~V4l2FrameBuffer();

    void* Map() override;
    int UnMap() override;

protected:
    friend class V4l2FrameBufferAllocator;

    V4l2FrameBuffer(V4l2FrameBufferAllocator* allocator, FrameBufferInfo& info);

private:
    V4l2FrameBufferAllocator* allocator_;
};

class DrmFrameBuffer : public FrameBuffer {
public:
    virtual ~DrmFrameBuffer();

    void* Map() override;
    int UnMap() override;
    uint32_t frameBufferId() const;

protected:
    friend class DrmFrameBufferAllocator;

    DrmFrameBuffer(DrmFrameBufferAllocator* allocator, FrameBufferInfo& info, DrmDumbBuffer* buffer,
                   uint32_t id);

    DrmFrameBuffer(DrmFrameBufferAllocator* allocator, FrameBufferInfo& info, uint32_t id);

private:
    DrmFrameBufferAllocator* allocator_;
    std::unique_ptr<DrmDumbBuffer> dumb_buffer_;
    uint32_t id_;
};

}  // namespace rvcam
}  // namespace rockchip

#endif
