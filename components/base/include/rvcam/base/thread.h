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
#ifndef ROCKCHIP_RVCAM_THREAD_H
#define ROCKCHIP_RVCAM_THREAD_H

#include <rvcam/base/log.h>

#include <sys/syscall.h>
#include <unistd.h>

#include <condition_variable>
#include <mutex>
#include <stdexcept>
#include <thread>

namespace rockchip {
namespace rvcam {

class Thread {
public:
    enum class Priority { kLow, kNormal, kHigh };

    Thread();

    Thread(const Thread&) = delete;
    Thread& operator=(const Thread&) = delete;

    Thread(Thread&& other) noexcept;

    Thread& operator=(Thread&& other) noexcept;

    ~Thread();

    template <typename Function, typename... Args>
    void start(Function&& f, Args&&... args) {
        if (joinable()) {
            LOG_ERROR("rvcam_base", "Thread already started");
            // FIXME(Cody): Something goes wrong somewhere else
            thread_.detach();
            // return;
        }
        {
            std::unique_lock<std::mutex> lg(mutex_);
            stop_flag_ = false;
        }
        thread_ = std::thread([this, f = std::forward<Function>(f),
                               args = std::make_tuple(std::forward<Args>(args)...)]() mutable {
            setPriority(priority_);
            setAffinity(affinity_);

            std::apply(std::move(f), std::move(args));

            {
                std::unique_lock<std::mutex> lg(mutex_);
                stop_flag_ = true;
            }
            stop_cond_.notify_all();
        });
    }

    void join();
    bool joinable() const noexcept;

    void stop();
    bool stopped() noexcept;

    void setPriority(Priority priority);
    Priority getPriority() const noexcept;

    void setAffinity(int cpu);
    int getAffinity() noexcept;

    static void setName(const std::string& name) noexcept;
    static std::string getName() noexcept;

private:
    void swap(Thread& other) noexcept {
        std::swap(thread_, other.thread_);
        std::swap(priority_, other.priority_);
        std::swap(affinity_, other.affinity_);
        std::swap(stop_flag_, other.stop_flag_);
    }

    std::thread thread_;
    Priority priority_ = Priority::kNormal;
    int affinity_;
    bool stop_flag_ = true;
    mutable std::mutex mutex_;
    std::condition_variable stop_cond_;
};

}  // namespace rvcam
}  // namespace rockchip

#endif  // ROCKCHIP_RVCAM_THREAD_H
