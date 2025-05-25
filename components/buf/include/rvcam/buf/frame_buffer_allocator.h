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
#ifndef ROCKCHIP_RVCAM_FRAME_BUFFER_ALLOCATOR_H
#define ROCKCHIP_RVCAM_FRAME_BUFFER_ALLOCATOR_H

#include "frame_buffer.h"
#include "pixel_format.h"

#include <rvcam/base/export.h>
#include <rvcam/drm/drm_device.h>

#include <stdint.h>

#include <array>
#include <mutex>
#include <unordered_map>

namespace rockchip {
namespace rvcam {

RVCAM_EXPORT class FrameBufferAllocator {
public:
    virtual ~FrameBufferAllocator() = default;
    virtual int Allocate(FrameBufferInfo& info, FrameBuffer** buffer) = 0;
    virtual int Free(FrameBuffer* buffer) = 0;
    virtual void* Map(FrameBuffer* buffer) = 0;
    virtual int UnMap(FrameBuffer* buffer) = 0;
};

#ifdef __ANDROID__
RVCAM_EXPORT class GrallocFrameBufferAllocator : public FrameBufferAllocator {
public:
    GrallocFrameBufferAllocator();
    virtual ~GrallocFrameBufferAllocator();

    int Allocate(FrameBufferInfo& info, FrameBuffer** buffer) override;
    int Free(FrameBuffer* buffer) override;
    void* Map(FrameBuffer* buffer) override;
    int UnMap(FrameBuffer* buffer) override;

    int ImportBuffer(FrameBufferInfo& info, const native_handle_t* rawHandle, FrameBuffer** buffer);
    int FreeRawHandle(native_handle_t* handle);
};
#endif

RVCAM_EXPORT class V4l2FrameBufferAllocator : public FrameBufferAllocator {
public:
    V4l2FrameBufferAllocator();
    virtual ~V4l2FrameBufferAllocator();

    int Allocate(FrameBufferInfo& info, FrameBuffer** buffer) override;
    int Free(FrameBuffer* buffer) override;
    void* Map(FrameBuffer* buffer) override;
    int UnMap(FrameBuffer* buffer) override;
};

RVCAM_EXPORT class DrmFrameBufferAllocator : public FrameBufferAllocator {
public:
    DrmFrameBufferAllocator(std::shared_ptr<DrmDevice>& device);
    virtual ~DrmFrameBufferAllocator();

    int Allocate(FrameBufferInfo& info, FrameBuffer** buffer) override;
    int Free(FrameBuffer* buffer) override;
    void* Map(FrameBuffer* buffer) override;
    int UnMap(FrameBuffer* buffer) override;

    int ImportFromBufferFd(FrameBufferInfo& info, int dma_fd, FrameBuffer** buffer);

private:
    std::shared_ptr<DrmDevice> device_;
};

RVCAM_EXPORT class DmaFrameBufferAllocator : public FrameBufferAllocator {
public:
    DmaFrameBufferAllocator();
    virtual ~DmaFrameBufferAllocator();

    int Allocate(FrameBufferInfo& info, FrameBuffer** buffer) override;
    int Free(FrameBuffer* buffer) override;
    void* Map(FrameBuffer* buffer) override;
    int UnMap(FrameBuffer* buffer) override;

private:
    std::mutex dma_heap_mutex_;
    std::unordered_map<DmaHeap, UniqueFd> dma_heap_fds_;
    int OpenDmaHeap(DmaHeap heap);
};

}  // namespace rvcam
}  // namespace rockchip

#endif
