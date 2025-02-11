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
#ifndef ROCKCHIP_RVCAM_DMA_BUFFER_H
#define ROCKCHIP_RVCAM_DMA_BUFFER_H

#include "rvcam/base/unique_fd.h"

#include <memory>

namespace rockchip {
namespace rvcam {

enum class DmaBufferDirection { kBidirectional, kDeviceToCPU, kCPUToDevice, kNone };

class DmaBuffer {
public:
    explicit DmaBuffer(int fd, size_t size, void* ptr = nullptr);
    virtual ~DmaBuffer();
    DmaBuffer(const DmaBuffer&) = delete;
    DmaBuffer& operator=(const DmaBuffer&) = delete;

    static int Sync(int fd, DmaBufferDirection direction, bool start);

    int BeginCpuAccess(DmaBufferDirection direction);
    int EndCpuAccess(DmaBufferDirection direction);

    void* Map();
    void UnMap();
    int GetFd();
    size_t GetSize();
    int Release();
    bool Mapped();

    void SetOffset(uint64_t offset);
    void SetUserPtr(void* ptr);

private:
    UniqueFd fd_;
    size_t size_;
    void* ptr_;
    uint64_t offset_;
    // TODO(Cody): modern implement of dma_buf
    // does not need name to import/export?
    // std::string name_;
};

}  // namespace rvcam
}  // namespace rockchip

#endif
