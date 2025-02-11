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
#ifndef ROCKCHIP_RVCAM_RGA_IMG_OPT_H
#define ROCKCHIP_RVCAM_RGA_IMG_OPT_H

#include <rvcam/imgproc/image_operator.h>

#include <memory>
#include <mutex>

namespace rockchip {
namespace rvcam {

struct RgaOps;
struct RgaPrivData;

class RgaImageOperator : public ImgOptApi {
public:
    RgaImageOperator();
    RgaImageOperator(const RgaImageOperator&) = delete;
    RgaImageOperator& operator=(const RgaImageOperator&) = delete;

    virtual ~RgaImageOperator();

    int resize(const ImageBuffer& src, ImageBuffer& dst, double factor_x, double factor_y,
               int interpolation, int sync, int* release_fence_fd) final;
    int crop(const ImageBuffer& src, ImageBuffer& dst, ImageRect rect, int sync,
             int* release_fence_fd) final;
    int cvtcolor(ImageBuffer& src, ImageBuffer& dst, int sfmt, int dfmt, int mode, int sync,
                 int* release_fence_fd) final;
    int rotate(const ImageBuffer& src, ImageBuffer& dst, int rotation, int sync,
               int* release_fence_fd) final;
    int flip(const ImageBuffer& src, ImageBuffer& dst, int mode, int sync,
             int* release_fence_fd) final;
    int copy(const ImageBuffer& src, ImageBuffer& dst, int sync, int* release_fence_fd) final;
    int process(const ImageBuffer& src, ImageBuffer& dst, ImageBuffer& pat, ImageRect srect,
                ImageRect drect, ImageRect prect, int sync, int* release_fence_fd, int usage) final;

    int control(const std::string key, void* value) final;

    int sync(int release_fence_fd) final;

    RgaPrivData& priv() const { return *rga_pri_; }

    static RgaOps& ops() { return *rga_ops_; }

private:
    int resolve_symbles(void);

    static std::unique_ptr<RgaOps> rga_ops_;
    static std::mutex mutex_;

    std::unique_ptr<RgaPrivData> rga_pri_;
};

}  // namespace rvcam
}  // namespace rockchip

#endif  // ROCKCHIP_RVCAM_RGA_IMG_OPT_H
