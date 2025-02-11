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
#ifndef ROCKCHIP_RVCAM_UNIQUE_FD_H
#define ROCKCHIP_RVCAM_UNIQUE_FD_H

#include <rvcam/base/export.h>
#include <rvcam/base/log.h>

#include <unistd.h>

#if defined(__BIONIC__) && __ANDROID_API__ >= __ANDROID_API_Q__
#include <android/fdsan.h>
#endif

// #define DEBUG_FD

namespace rockchip {
namespace rvcam {

class RVCAM_EXPORT UniqueFd {
public:
    UniqueFd() { Set(-1); }
    explicit UniqueFd(int fd) { Set(fd); }

    UniqueFd(const UniqueFd&) = delete;
    UniqueFd& operator=(const UniqueFd&) = delete;

    UniqueFd(UniqueFd&& rhs) noexcept { Set(rhs.Release(), &rhs); }

    UniqueFd& operator=(UniqueFd&& rhs) {
        Set(rhs.Release(), &rhs);
        return *this;
    }

    UniqueFd& operator=(int rhs) {
        fd_ = Set(rhs);
        return *this;
    }

    ~UniqueFd() {
        if (fd_ >= 0) {
            Close(fd_, this);
        }
    }

    int Release() __attribute__((warn_unused_result)) {
        int old_fd = fd_;
#ifdef DEBUG_FD
        LOG_VERBOSE("rvcam_base", "Release fd(%d)\n", fd_);
#endif
        Set(-1);
        return old_fd;
    }

    bool IsValid() const { return fd_ >= 0; }

    void Reset() { Set(-1); }

    bool operator>=(int rhs) const { return Get() >= rhs; }

    bool operator<(int rhs) const { return Get() < rhs; }

    bool operator==(int rhs) const { return Get() == rhs; }

    bool operator!=(int rhs) const { return Get() == rhs; }

    bool operator==(const UniqueFd& rhs) { return Get() == rhs.Get(); }

    bool operator!=(const UniqueFd& rhs) { return Get() != rhs.Get(); }

    bool operator!() const = delete;

    operator int() const { return Get(); }  // NOLINT

    int Get() const {
#ifdef DEBUG_FD
        LOG_VERBOSE("rvcam_base", "Get fd(%d)\n", fd_);
#endif
        return fd_;
    }

    void Close(int fd, void* addr = nullptr) {
#ifdef DEBUG_FD
        LOG_VERBOSE("rvcam_base", "Closing fd(%d) %p\n", fd_, addr);
#endif
#if defined(__BIONIC__) && __ANDROID_API__ >= __ANDROID_API_Q__
        uint64_t tag = android_fdsan_create_owner_tag(ANDROID_FDSAN_OWNER_TYPE_UNIQUE_FD,
                                                      reinterpret_cast<uint64_t>(addr));
        android_fdsan_close_with_tag(fd, tag);
#else
        ::close(fd);
#endif
    }

    void Tag(int fd, void* old_addr, void* new_addr) {
#if defined(__BIONIC__) && __ANDROID_API__ >= __ANDROID_API_Q__
        uint64_t old_tag = android_fdsan_create_owner_tag(ANDROID_FDSAN_OWNER_TYPE_UNIQUE_FD,
                                                          reinterpret_cast<uint64_t>(old_addr));
        uint64_t new_tag = android_fdsan_create_owner_tag(ANDROID_FDSAN_OWNER_TYPE_UNIQUE_FD,
                                                          reinterpret_cast<uint64_t>(new_addr));
        android_fdsan_exchange_owner_tag(fd, old_tag, new_tag);
#endif
    }

    int Set(int fd, void* old_addr = nullptr) {
        if (fd_ == fd) {
            return fd_;
        }
        if (fd_ >= 0) {
            Close(fd_, this);
        }
        fd_ = fd;
        if (fd >= 0) {
            Tag(fd, old_addr, this);
#ifdef DEBUG_FD
            LOG_VERBOSE("rvcam_base", "Own fd(%d)\n", fd_);
#endif
        }
        return fd_;
    }

private:
    int fd_{-1};
};

}  // namespace rvcam
}  // namespace rockchip

#endif  // ROCKCHIP_RVCAM_UNIQUE_FD_H
