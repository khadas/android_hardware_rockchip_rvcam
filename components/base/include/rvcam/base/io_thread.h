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
#ifndef ROCKCHIP_RVCAM_IO_THREAD_H
#define ROCKCHIP_RVCAM_IO_THREAD_H

#include <rvcam/base/epoll.h>
#include <rvcam/base/error.h>
#include <rvcam/base/export.h>
#include <rvcam/base/thread.h>

#include <atomic>
#include <cstdint>

namespace rockchip {
namespace rvcam {

class RVCAM_EXPORT IoThread {
public:
    constexpr static int kDefaultTimeoutMs = -1;

    IoThread();

    void SetTimeout(int timeout_ms);
    void AddHandler(int fd, Epoll::Handler handler, uint32_t events = EPOLLIN);
    void RemoveHandler(int fd);
    void Start();
    void Stop();

private:
    void Run();

    Epoll epoll_{};
    Thread thread_{};
    std::atomic<bool> stop_{true};
    int timeout_ms_{kDefaultTimeoutMs};
    UniqueFd wakeup_fd_{};
};

}  // namespace rvcam
}  // namespace rockchip

#endif  // ROCKCHIP_RVCAM_IO_THREAD_H
