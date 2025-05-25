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
#ifndef ROCKCHIP_RVCAM_VPSS_IMG_OPT_H
#define ROCKCHIP_RVCAM_VPSS_IMG_OPT_H

#include <rvcam/buf/frame_buffer.h>
#include <rvcam/imgproc/image_operator.h>

#include <mutex>
#include <vector>

namespace rockchip {
namespace rvcam {

class VpssImageOperator {
public:
    VpssImageOperator();
    VpssImageOperator(const VpssImageOperator&) = delete;
    virtual ~VpssImageOperator();
    int selchannel();
    int handle(int dev_id, const ImageBuffer& src, std::vector<std::shared_ptr<FrameBuffer>> vbufs);

private:
    UniqueFd fd_;
    std::mutex buffer_lock_;
};

}  // namespace rvcam
}  // namespace rockchip

#endif  // ROCKCHIP_RVCAM_VPSS_IMG_OPT_H
