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
#ifndef ROCKCHIP_RVCAM_V4L2_VIDEO_DEVICE_H
#define ROCKCHIP_RVCAM_V4L2_VIDEO_DEVICE_H

#include <linux/videodev2.h>
#include <rvcam/base/error.h>
#include <rvcam/base/export.h>
#include <rvcam/base/unique_fd.h>
#include <rvcam/v4l2/v4l2_buffer.h>
#include <rvcam/v4l2/v4l2_device.h>

#include <list>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace rockchip {
namespace rvcam {

struct RVCAM_EXPORT V4l2Format {
    struct Plane {
        uint32_t size{0};
        uint32_t bpl{0};
    };

    uint32_t fourcc{0};
    uint32_t width{0};
    uint32_t height{0};
    uint32_t colorspace{V4L2_COLORSPACE_DEFAULT};
    std::array<Plane, VIDEO_MAX_PLANES> planes{};
    uint32_t planes_count{1};
};

class RVCAM_EXPORT V4l2VideoDevice : public V4l2Device {
public:
    explicit V4l2VideoDevice(const std::string& dev_path);
    ~V4l2VideoDevice() = default;

    void Close();
    int QueryCap();
    uint32_t ReqBuffer(uint32_t count, uint32_t mem_type = V4L2_MEMORY_MMAP);
    int QueryBuffer();
    void ImportBuffer();
    int ExportBuffers();
    std::unique_ptr<V4l2Buffer> GetBuffer();
    void ReturnBuffer(std::unique_ptr<V4l2Buffer> buf);
    std::unique_ptr<V4l2Buffer> DequeBuffer();
    int QueueBuffer(std::unique_ptr<V4l2Buffer> buf);
    int StreamOn();
    int StreamOff();
    int GetFormat(V4l2Format& format);
    int SetFormat(const V4l2Format& format);
    int SetFormat(uint32_t width, uint32_t height, uint32_t fourcc);
    int GetSelection(uint32_t target, V4l2Rect& rect);
    int SetSelection(uint32_t target, const V4l2Rect& rect);
    std::list<struct v4l2_fmtdesc> EnumFormats();
    std::list<struct v4l2_frmsizeenum> EnumFrameSizes(uint32_t fourcc);
    int GetFrameSizeRange(uint32_t fourcc, V4l2FrameSizeRange& range);

    uint32_t GetBufferCount() const { return buf_cnt_; }
    const V4l2VideoDevice& SetBufferCount(uint32_t count) {
        buf_cnt_ = count;
        return *this;
    }
    uint32_t GetBufferType() const { return buf_type_; }
    const V4l2VideoDevice& SetBufferType(uint32_t buf_type) {
        buf_type_ = buf_type;
        return *this;
    }
    uint32_t GetMemType() const { return memory_type_; }
    const V4l2VideoDevice& SetMemType(uint32_t mem_type) {
        memory_type_ = mem_type;
        return *this;
    }
    uint32_t GetPlaneCount() const { return plane_cnt_; }
    bool IsMplane() const { return V4L2_TYPE_IS_MULTIPLANAR(GetBufferType()); }
    bool IsOutput() const { return V4L2_TYPE_IS_OUTPUT(GetBufferType()); }
    bool IsCapture() const { return !IsOutput(); }
    bool IsMeta() const;

    uint32_t GetBufferFlags() const { return buf_flags_; }
    const V4l2VideoDevice& SetBufferFlags(uint32_t flags) {
        buf_flags_ = flags;
        return *this;
    }

private:
    V4l2VideoDevice(const V4l2VideoDevice&) = delete;
    V4l2VideoDevice& operator=(const V4l2VideoDevice&) = delete;

    std::unique_ptr<V4l2Buffer> GetQueuedBuffer(unsigned int index);

    uint32_t memory_type_{V4L2_MEMORY_MMAP};
    V4l2Capability cap_{};
    uint32_t buf_type_{V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE};
    uint32_t plane_cnt_{1};
    uint32_t buf_cnt_{4};
    uint32_t buf_flags_{V4L2_BUF_FLAG_NO_CACHE_CLEAN | V4L2_BUF_FLAG_NO_CACHE_INVALIDATE};
    std::mutex buf_mutex_;
    std::vector<std::unique_ptr<V4l2Buffer>> buffers_{};
    std::mutex queued_buf_mutex_;
    std::vector<std::unique_ptr<V4l2Buffer>> queued_buffers_{};
};

}  // namespace rvcam
}  // namespace rockchip
#endif  // ROCKCHIP_RVCAM_V4L2_DEVICE_H
