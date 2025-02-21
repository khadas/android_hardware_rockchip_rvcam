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
#ifndef ROCKCHIP_RVCAM_EPOLL_H
#define ROCKCHIP_RVCAM_EPOLL_H

#include <rvcam/base/error.h>
#include <rvcam/base/unique_fd.h>

#include <sys/epoll.h>

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <vector>

namespace rockchip {
namespace rvcam {

class Epoll {
public:
    Epoll();

    typedef std::function<void(int fd, uint32_t events)> Handler;

    struct Event {
        Event(int fd, uint32_t events, Handler handler) :
              fd_(fd), events_(events), handler_(handler) {}
        int fd_ = -1;
        uint32_t events_ = 0;
        Handler handler_;
    };

    int Open();
    int RegisterHandler(int fd, Handler handler, uint32_t events = EPOLLIN);
    int UnregisterHandler(int fd);
    std::vector<std::shared_ptr<Epoll::Event>> Wait(int timeout_ms);

private:
    UniqueFd epoll_fd_{};
    std::map<int, std::shared_ptr<Epoll::Event>> epoll_handlers_{};
};

}  // namespace rvcam
}  // namespace rockchip

#endif  // ROCKCHIP_RVCAM_EPOLL_H
