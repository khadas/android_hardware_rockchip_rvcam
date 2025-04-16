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

#pragma once

#include <rvcam/base/error.h>
#include <rvcam/base/log.h>
#include <rvcam/base/thread.h>
#include <rvcam/buf/frame_buffer.h>
#include <rvcam/buf/frame_buffer_allocator.h>
#include <rvcam/rvcam_api.h>
#include <rvcam/rvcam_types.h>

#include <memory>
#include <vector>

namespace rockchip {
namespace rvcam {

class RvcamStream {
public:
    struct StreamConfig {
        int stream_id = 0;
        int width = 1920;
        int height = 1280;
        unsigned int format = RVCAM_FMT_NV12;
        unsigned int buffer_count = 3;
    };

    // Factory method to create a stream
    static std::unique_ptr<RvcamStream> CreateStream(const StreamConfig& config);

    // Start streaming
    int Start();

    // Stop streaming
    void Stop();

    // Check if streaming is active
    bool IsStreaming() const { return streaming_; }

    ~RvcamStream();

private:
    RvcamStream(const StreamConfig& config);

    // Initialize the stream
    int Initialize();

    static float GetBppFromFormat(rvcam_color_fmt_t fmt);
    int AllocateBuffers();
    int SetupBuffers();
    void CleanupResources();
    void StreamThread();

    StreamConfig config_;
    bool streaming_;
    rvcam_hndl_t handle_;
    std::vector<std::unique_ptr<FrameBuffer>> buffers_;
    std::unique_ptr<DmaFrameBufferAllocator> allocator_;
    Thread stream_thread_;
};

}  // namespace rvcam
}  // namespace rockchip