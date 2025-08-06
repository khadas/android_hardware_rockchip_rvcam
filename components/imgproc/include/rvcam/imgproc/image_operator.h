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
#ifndef ROCKCHIP_RVCAM_IMAGE_OPERATOR_H
#define ROCKCHIP_RVCAM_IMAGE_OPERATOR_H

#include <rvcam/base/error.h>
#include <rvcam/base/log.h>

#include <stdint.h>

#include <memory>
#include <string>

namespace rockchip {
namespace rvcam {

struct ImageRect {
    int x;      /* upper-left x */
    int y;      /* upper-left y */
    int width;  /* width */
    int height; /* height */
};

struct ImageBuffer {
    uint64_t cookies;
    uint32_t size;
    void* vir_addr; /* virtual address */
    void* phy_addr; /* physical address */
    int fd = {-1};  /* shared fd */
    int width;      /* width */
    int height;     /* height */
    int wstride;    /* wstride */
    int hstride;    /* hstride */
    int format;     /* format */

    friend bool operator<(const ImageBuffer& src, const ImageBuffer& dst) {
        return (static_cast<int64_t>(src.fd) + int64_t(src.vir_addr) + int64_t(src.phy_addr)) <
                (static_cast<int64_t>(dst.fd) + int64_t(dst.vir_addr) + int64_t(dst.phy_addr));
    }
};

enum ImageTransform {
    IMAGE_TRANSFORM_NONE = 0,
    IMAGE_ROTATE_90 = 1 << 0,
    IMAGE_ROTATE_180 = 1 << 1,
    IMAGE_ROTATE_270 = 1 << 2,
    IMAGE_FLIP_H = 1 << 3,
    IMAGE_FLIP_V = 1 << 4,
    IMAGE_FLIP_H_V = 1 << 5,
};

class ImgOptApi {
public:
    virtual int crop(const ImageBuffer& src, ImageBuffer& dst, ImageRect rect, int sync,
                     int* release_fence_fd) = 0;
    virtual int resize(const ImageBuffer& src, ImageBuffer& dst, double fx, double fy,
                       int interpolation, int sync, int* release_fence_fd) = 0;
    virtual int cvtcolor(ImageBuffer& src, ImageBuffer& dst, int sfmt, int dfmt, int mode, int sync,
                         int* release_fence_fd) = 0;
    virtual int rotate(const ImageBuffer& src, ImageBuffer& dst, int rotation, int sync,
                       int* release_fence_fd) = 0;
    virtual int flip(const ImageBuffer& src, ImageBuffer& dst, int mode, int sync,
                     int* release_fence_fd) = 0;
    virtual int copy(const ImageBuffer& src, ImageBuffer& dst, int sync, int* release_fence_fd) = 0;
    virtual int process(const ImageBuffer& src, ImageBuffer& dst, ImageBuffer& pat, ImageRect srect,
                        ImageRect drect, ImageRect prect, int sync, int* release_fence_fd,
                        int usage) = 0;

    virtual int control(const std::string key, void* value) = 0;

    virtual int sync(int release_fence_fd) = 0;

protected:
    virtual ~ImgOptApi() = default;
};

template <typename OptImpl>
class ImageOperator {
public:
    ImageOperator() = default;
    ImageOperator(const ImageOperator&) = delete;
    ImageOperator& operator=(const ImageOperator&) = delete;
    ~ImageOperator() = default;

    int resize(const ImageBuffer& src, ImageBuffer& dst, double factor_x, double factor_y,
               int interpolation = 0, int sync = 1, int* release_fence_fd = NULL) {
        return impl().resize(src, dst, factor_x, factor_y, interpolation, sync, release_fence_fd);
    }
    int crop(const ImageBuffer& src, ImageBuffer& dst, const ImageRect& rect, int sync = 1,
             int* release_fence_fd = NULL) {
        return impl().crop(src, dst, rect, sync, release_fence_fd);
    }
    int cvtcolor(ImageBuffer& src, ImageBuffer& dst, int sfmt, int dfmt, int mode = 0, int sync = 1,
                 int* release_fence_fd = NULL) {
        return impl().cvtcolor(src, dst, sfmt, dfmt, mode, sync, release_fence_fd);
    }
    int rotate(const ImageBuffer& src, ImageBuffer& dst, int rotation, int sync = 1,
               int* release_fence_fd = NULL) {
        return impl().rotate(src, dst, rotation, sync, release_fence_fd);
    }
    int flip(const ImageBuffer& src, ImageBuffer& dst, int mode, int sync = 1,
             int* release_fence_fd = NULL) {
        return impl().flip(src, dst, mode, sync, release_fence_fd);
    }
    int copy(const ImageBuffer& src, ImageBuffer& dst, int sync = 1, int* release_fence_fd = NULL) {
        return impl().copy(src, dst, sync, release_fence_fd);
    }
    int process(const ImageBuffer& src, ImageBuffer& dst, ImageBuffer& pat, ImageRect srect,
                ImageRect drect, ImageRect prect, int sync, int* release_fence_fd, int usage) {
        return impl().process(src, dst, pat, srect, drect, prect, sync, release_fence_fd, usage);
    }
    int control(const std::string key, void* value) { return impl().control(key, value); }
    int sync(int release_fence_fd) { return impl().sync(release_fence_fd); }

private:
    ImgOptApi& impl() { return static_cast<ImgOptApi&>(impl_); }

    OptImpl impl_;
};

}  // namespace rvcam
}  // namespace rockchip

#endif  // ROCKCHIP_RVCAM_IMAGE_OPERATOR_H
