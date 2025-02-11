/*
 * Copyright (C) 2016 The Android Open Source Project
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *      http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#include "bufferCopyRga.h"

#include "bufferCopy.h"

#include <android-base/logging.h>
#include <linux/videodev2.h>
#include <rvcam/imgproc/image_operator.h>
#include <rvcam/imgproc/rga_image_operator.h>

#include <platform_gralloc4.h>
#include <GrallocOps.h>

#include <libyuv.h>

#include <algorithm>

namespace android {
namespace hardware {
namespace automotive {
namespace evs {
namespace V1_1 {
namespace implementation {

using rockchip::rvcam::ImageBuffer;
using rockchip::rvcam::ImageOperator;
using rockchip::rvcam::RgaImageOperator;

// Round up to the nearest multiple of the given alignment value
template <unsigned alignment>
int align(int value) {
    static_assert((alignment && !(alignment & (alignment - 1))), "alignment must be a power of 2");

    unsigned mask = alignment - 1;
    return (value + mask) & ~mask;
}

ImageBuffer ImageBuffer_fromBufferDesc(const BufferDesc& tgtBuff) {
    ImageBuffer buf{};
    const AHardwareBuffer_Desc* pDesc =
            reinterpret_cast<const AHardwareBuffer_Desc*>(&tgtBuff.buffer.description);
    int fd = -1;
    RkRgaGetHandleFd(tgtBuff.buffer.nativeHandle, &fd);
    assert(fd >= 0);
    buf.fd = fd;
    buf.width = pDesc->width;
    buf.height = pDesc->height;
    buf.wstride = pDesc->stride;
    buf.hstride = pDesc->height;

    return buf;
}

void fillNV21FromNV21Rga(const BufferDesc& tgtBuff, uint8_t* tgt, void* imgData, void* buf,
                         unsigned imgStride) {
    auto dst = ImageBuffer_fromBufferDesc(tgtBuff);
    dst.vir_addr = tgt;
    dst.format = V4L2_PIX_FMT_NV21;

    auto src = dst;
    src.fd = -1;
    src.vir_addr = imgData;

    auto opt = ImageOperator<RgaImageOperator>();

    if (OK != opt.copy(src, dst)) {
        fillNV21FromNV21(tgtBuff, tgt, imgData, buf, imgStride);
    }
}

void fillNV21FromYUYVRga(const BufferDesc& tgtBuff, uint8_t* tgt, void* imgData, void* buf,
                         unsigned imgStride) {
    auto dst = ImageBuffer_fromBufferDesc(tgtBuff);
    dst.vir_addr = tgt;
    dst.format = V4L2_PIX_FMT_NV21;

    auto src = dst;
    src.fd = -1;
    src.vir_addr = imgData;
    src.format = V4L2_PIX_FMT_YUYV;

    auto opt = ImageOperator<RgaImageOperator>();

    if (OK != opt.cvtcolor(src, dst, V4L2_PIX_FMT_YUYV, V4L2_PIX_FMT_NV21, 0)) {
        fillNV21FromYUYV(tgtBuff, tgt, imgData, buf, imgStride);
    }
}

void fillRGBAFromYUYVRga(const BufferDesc& tgtBuff, uint8_t* tgt, void* imgData, void* buf,
                         unsigned imgStride) {
    auto dst = ImageBuffer_fromBufferDesc(tgtBuff);
    dst.vir_addr = tgt;
    dst.format = V4L2_PIX_FMT_RGBA32;

    auto src = dst;
    src.fd = -1;
    src.vir_addr = imgData;
    src.format = V4L2_PIX_FMT_YUYV;

    auto opt = ImageOperator<RgaImageOperator>();

    if (OK != opt.cvtcolor(src, dst, V4L2_PIX_FMT_YUYV, V4L2_PIX_FMT_RGBA32, 0)) {
        fillRGBAFromYUYV(tgtBuff, tgt, imgData, buf, imgStride);
    }
}

void fillRGBAFromNV12Rga(const BufferDesc& tgtBuff, uint8_t* tgt, void* imgData, void* buf,
                         unsigned imgStride) {
    (void)imgStride;
    (void)buf;
    auto dst = ImageBuffer_fromBufferDesc(tgtBuff);
    dst.vir_addr = tgt;
    dst.format = V4L2_PIX_FMT_RGBA32;

    auto src = dst;
    src.fd = -1;
    src.vir_addr = imgData;
    src.format = V4L2_PIX_FMT_NV12;

    auto opt = ImageOperator<RgaImageOperator>();

    if (OK != opt.cvtcolor(src, dst, V4L2_PIX_FMT_NV12, V4L2_PIX_FMT_RGBA32, 0)) {
        LOG(ERROR) << "Failed to convert NV12 to RGBA using rga!!!.";
    }
}

void fillRGBAFromNV21Rga(const BufferDesc& tgtBuff, uint8_t* tgt, void* imgData, void* buf,
                         unsigned imgStride) {
    (void)imgStride;
    (void)buf;
    auto dst = ImageBuffer_fromBufferDesc(tgtBuff);
    dst.vir_addr = tgt;
    dst.format = V4L2_PIX_FMT_RGBA32;

    auto src = dst;
    src.fd = -1;
    src.vir_addr = imgData;
    src.format = V4L2_PIX_FMT_NV21;

    auto opt = ImageOperator<RgaImageOperator>();

    if (OK != opt.cvtcolor(src, dst, V4L2_PIX_FMT_NV21, V4L2_PIX_FMT_RGBA32, 0)) {
        LOG(ERROR) << "Failed to convert NV21 to RGBA using rga!!!.";
    }
}

void fillRGBAFromNV16Rga(const BufferDesc& tgtBuff, uint8_t* tgt, void* imgData, void* buf,
                         unsigned imgStride) {
    (void)imgStride;
    (void)buf;
    auto dst = ImageBuffer_fromBufferDesc(tgtBuff);
    dst.vir_addr = tgt;
    dst.format = V4L2_PIX_FMT_RGBA32;

    auto src = dst;
    src.fd = -1;
    src.vir_addr = imgData;
    src.format = V4L2_PIX_FMT_NV16;

    auto opt = ImageOperator<RgaImageOperator>();

    if (OK != opt.cvtcolor(src, dst, V4L2_PIX_FMT_NV16, V4L2_PIX_FMT_RGBA32, 0)) {
        LOG(ERROR) << "Failed to convert NV16 to RGBA using rga!!!.";
    }
}

void fillRGBAFromNV61Rga(const BufferDesc& tgtBuff, uint8_t* tgt, void* imgData, void* buf,
                         unsigned imgStride) {
    (void)imgStride;
    (void)buf;
    auto dst = ImageBuffer_fromBufferDesc(tgtBuff);
    dst.vir_addr = tgt;
    dst.format = V4L2_PIX_FMT_RGBA32;

    auto src = dst;
    src.fd = -1;
    src.vir_addr = imgData;
    src.format = V4L2_PIX_FMT_NV61;

    auto opt = ImageOperator<RgaImageOperator>();

    if (OK != opt.cvtcolor(src, dst, V4L2_PIX_FMT_NV61, V4L2_PIX_FMT_RGBA32, 0)) {
        LOG(ERROR) << "Failed to convert NV61 to RGBA using rga!!!.";
    }
}

void fillRGBAFromUYVYRga(const BufferDesc& tgtBuff, uint8_t* tgt, void* imgData, void* buf,
                         unsigned imgStride) {
    auto dst = ImageBuffer_fromBufferDesc(tgtBuff);
    dst.vir_addr = tgt;
    dst.format = V4L2_PIX_FMT_RGBA32;

    auto src = dst;
    src.fd = -1;
    src.vir_addr = imgData;
    src.format = V4L2_PIX_FMT_UYVY;

    auto opt = ImageOperator<RgaImageOperator>();

    if (OK != opt.cvtcolor(src, dst, V4L2_PIX_FMT_UYVY, V4L2_PIX_FMT_RGBA32, 0)) {
        fillRGBAFromUYVY(tgtBuff, tgt, imgData, buf, imgStride);
    }
}

void fillYUYVFromYUYVRga(const BufferDesc& tgtBuff, uint8_t* tgt, void* imgData, void* buf,
                         unsigned imgStride) {
    auto dst = ImageBuffer_fromBufferDesc(tgtBuff);
    dst.vir_addr = tgt;
    dst.format = V4L2_PIX_FMT_YUYV;

    auto src = dst;
    src.fd = -1;
    src.vir_addr = imgData;
    src.format = V4L2_PIX_FMT_YUYV;

    auto opt = ImageOperator<RgaImageOperator>();

    if (OK != opt.copy(src, dst)) {
        fillYUYVFromYUYV(tgtBuff, tgt, imgData, buf, imgStride);
    }
}

void fillYUYVFromUYVYRga(const BufferDesc& tgtBuff, uint8_t* tgt, void* imgData, void* buf,
                         unsigned imgStride) {
    auto dst = ImageBuffer_fromBufferDesc(tgtBuff);
    dst.vir_addr = tgt;
    dst.format = V4L2_PIX_FMT_YUYV;

    auto src = dst;
    src.fd = -1;
    src.vir_addr = imgData;
    src.format = V4L2_PIX_FMT_UYVY;

    auto opt = ImageOperator<RgaImageOperator>();

    if (OK != opt.cvtcolor(src, dst, V4L2_PIX_FMT_UYVY, V4L2_PIX_FMT_YUYV, 0)) {
        fillYUYVFromUYVY(tgtBuff, tgt, imgData, buf, imgStride);
    }
}

}  // namespace implementation
}  // namespace V1_1
}  // namespace evs
}  // namespace automotive
}  // namespace hardware
}  // namespace android
