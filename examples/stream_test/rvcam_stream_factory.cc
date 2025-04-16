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

#include "rvcam_stream_factory.h"

#include <chrono>
#include <thread>

namespace rockchip {
namespace rvcam {

std::unique_ptr<RvcamStream> RvcamStream::CreateStream(const StreamConfig& config) {
    auto stream = std::unique_ptr<RvcamStream>(new RvcamStream(config));
    if (stream->Initialize() != OK) {
        return nullptr;
    }
    return stream;
}

RvcamStream::RvcamStream(const StreamConfig& config) :
      config_(config), streaming_(false), handle_(nullptr) {}

RvcamStream::~RvcamStream() {
    Stop();
    CleanupResources();
}

int RvcamStream::Initialize() {
    // Open the camera stream
    handle_ = rvcam_open(config_.stream_id);
    if (handle_ == nullptr) {
        LOG_ERROR("RvcamStream", "Failed to open stream %d", config_.stream_id);
        return -ENODEV;
    }

    // Allocate DMA buffers
    int ret = AllocateBuffers();
    if (ret != OK) {
        CleanupResources();
        return ret;
    }

    // Setup buffers for streaming
    ret = SetupBuffers();
    if (ret != OK) {
        CleanupResources();
        return ret;
    }

    return OK;
}

int RvcamStream::Start() {
    if (streaming_) {
        return OK;
    }

    int ret = rvcam_start(handle_);
    if (ret != OK) {
        LOG_ERROR("RvcamStream", "Failed to start stream");
        return ret;
    }

    streaming_ = true;
    stream_thread_.start([this]() { StreamThread(); });

    return OK;
}

void RvcamStream::Stop() {
    if (!streaming_) {
        return;
    }

    streaming_ = false;
    if (!stream_thread_.stopped()) {
        stream_thread_.stop();
        stream_thread_.join();
    }

    if (handle_) {
        rvcam_stop(handle_);
        rvcam_close(handle_);
    }
}

float RvcamStream::GetBppFromFormat(rvcam_color_fmt_t fmt) {
    float bpp = 0;

    switch (fmt) {
        case RVCAM_FMT_BGR32:
        case RVCAM_FMT_ABGR32:
        case RVCAM_FMT_XBGR32:
        case RVCAM_FMT_BGRA32:
        case RVCAM_FMT_BGRX32:
        case RVCAM_FMT_RGB32:
        case RVCAM_FMT_RGBA32:
        case RVCAM_FMT_RGBX32:
        case RVCAM_FMT_ARGB32:
        case RVCAM_FMT_XRGB32:
            bpp = 4.0;
            break;
        case RVCAM_FMT_BGR24:
        case RVCAM_FMT_RGB24:
        case RVCAM_FMT_NV24:
        case RVCAM_FMT_NV42:
            bpp = 3.0;
            break;
        case RVCAM_FMT_NV16:
        case RVCAM_FMT_NV61:
            bpp = 2.0;
            break;
        case RVCAM_FMT_YVU420:
        case RVCAM_FMT_YUV420:
        case RVCAM_FMT_NV21:
        case RVCAM_FMT_NV12:
            bpp = 1.5;
            break;
        default:
            LOG_ERROR("RvcamStream", "Unsupported format 0x%x", fmt);
            break;
    }

    return bpp;
}

int RvcamStream::AllocateBuffers() {
    allocator_ = std::make_unique<DmaFrameBufferAllocator>();
    buffers_.resize(config_.buffer_count);

    float bpp = GetBppFromFormat(static_cast<rvcam_color_fmt_t>(config_.format));
    FrameBufferInfo info = {
            .owner = FrameBufferOwner::kDmaHeap,
            .format = static_cast<rvcam_color_fmt_t>(config_.format),
            .heap = DmaHeap::kDmaHeapSystemUncached,
            .width = static_cast<uint32_t>(config_.width),
            .height = static_cast<uint32_t>(config_.height),
            .size = static_cast<uint32_t>(config_.width * config_.height * bpp),
    };

    for (unsigned int i = 0; i < config_.buffer_count; i++) {
        FrameBuffer* buffer = nullptr;
        int ret = allocator_->Allocate(info, &buffer);
        if (ret != OK) {
            LOG_ERROR("RvcamStream", "Failed to allocate buffer");
            return ret;
        }
        buffers_[i] = std::move(std::unique_ptr<FrameBuffer>(buffer));
    }

    return OK;
}

int RvcamStream::SetupBuffers() {
    rvcam_buffers_t buffers{};
    buffers.color_fmt = static_cast<rvcam_color_fmt_t>(config_.format);
    buffers.n_buffers = config_.buffer_count;
    buffers.buffers = (rvcam_buffer_t*)malloc(sizeof(rvcam_buffer_t) * buffers.n_buffers);
    if (buffers.buffers == nullptr) {
        LOG_ERROR("RvcamStream", "Failed to allocate memory for buffers param");
        return -ENOMEM;
    }

    for (unsigned int i = 0; i < buffers.n_buffers; i++) {
        buffers.buffers[i].n_planes = 1;
        for (unsigned int j = 0; j < buffers.buffers[i].n_planes; j++) {
            buffers.buffers[i].planes[j] = {static_cast<unsigned int>(config_.width),
                                            static_cast<unsigned int>(config_.height),
                                            static_cast<unsigned int>(config_.width),
                                            static_cast<unsigned int>(buffers_[i]->size()),
                                            0,
                                            -1};
            buffers.buffers[i].planes[0].size = (unsigned int)buffers_[i]->size();
            buffers.buffers[i].planes[0].fd = buffers_[i]->plane()->fd.Get();
        }
        buffers.buffers[i].cookies = i;
        buffers.buffers[i].color_fmt = static_cast<rvcam_color_fmt_t>(config_.format);
        buffers.buffers[i].source_crop = {0, 0, 0, 0};
        buffers.buffers[i].transform = RVCAM_ROTATE_NONE;
    }

    buffers.is_group = false;
    int ret = rvcam_s_buffers(handle_, &buffers);
    free(buffers.buffers);

    if (ret != OK) {
        LOG_ERROR("RvcamStream", "Failed to set buffers");
        return ret;
    }

    return OK;
}

void RvcamStream::CleanupResources() {
    if (handle_) {
        handle_ = nullptr;
    }

    for (auto& buffer : buffers_) {
        buffer.reset();
    }
    buffers_.clear();

    allocator_.reset();
}

void RvcamStream::StreamThread() {
    rvcam_frame_info_t info{};
    uint64_t cookies = 0;

    while (streaming_) {
        auto ret = rvcam_get_frame(handle_, &info, 100, 0);
        if (ret == OK) {
            rvcam_release_frame(handle_, cookies);
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
}

}  // namespace rvcam
}  // namespace rockchip