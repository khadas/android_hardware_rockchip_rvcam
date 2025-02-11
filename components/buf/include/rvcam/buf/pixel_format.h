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
#ifndef ROCKCHIP_RVCAM_PIXEL_FORMAT_H
#define ROCKCHIP_RVCAM_PIXEL_FORMAT_H

#include <rvcam/base/export.h>

#include <climits>
#include <cstdint>
#include <string>

namespace rockchip {
namespace rvcam {

constexpr uint32_t __fourcc(char a, char b, char c, char d) {
    return (static_cast<uint32_t>(a) << 0) | (static_cast<uint32_t>(b) << 8) |
            (static_cast<uint32_t>(c) << 16) | (static_cast<uint32_t>(d) << 24);
}

RVCAM_EXPORT enum class FourccFormat : uint32_t {
    /** YUV formats **/
    kFormatGREY8 = __fourcc('G', 'R', 'E', 'Y'),

    kFormatNV16 = __fourcc('N', 'V', '1', '6'),
    kFormatNV61 = __fourcc('N', 'V', '6', '1'),
    kFormatNV12 = __fourcc('N', 'V', '1', '2'),
    kFormatNV21 = __fourcc('N', 'V', '2', '1'),
    kFormatYV12 = __fourcc('Y', 'V', '1', '2'),
    kFormatYU12 = __fourcc('Y', 'U', '1', '2'),
    kFormatYUYV = __fourcc('Y', 'U', 'Y', 'V'),
    kFormatYVYU = __fourcc('Y', 'V', 'Y', 'U'),
    kFormatUYVY = __fourcc('U', 'Y', 'V', 'Y'),
    kFormatVYUY = __fourcc('V', 'Y', 'U', 'Y'),

    /** RGB formats **/
    kFormatRGB24 = __fourcc('R', 'G', 'B', '3'),
    kFormatBGR24 = __fourcc('B', 'G', 'R', '3'),
    kFormatRGB565 = __fourcc('R', 'G', 'B', 'P'),
    kFormatRGB666 = __fourcc('R', 'G', 'B', 'H'),

    kFormatABGR32 = __fourcc('A', 'R', '2', '4'),
    kFormatXBGR32 = __fourcc('X', 'R', '2', '4'),
    kFormatBGRA32 = __fourcc('R', 'A', '2', '4'),
    kFormatBGRX32 = __fourcc('R', 'X', '2', '4'),
    kFormatRGBA32 = __fourcc('A', 'B', '2', '4'),
    kFormatRGBX32 = __fourcc('X', 'B', '2', '4'),
    kFormatARGB32 = __fourcc('B', 'A', '2', '4'),
    kFormatXRGB32 = __fourcc('X', 'R', '2', '4'),

    /** Bayer formats **/
    kFormatRGGB8 = __fourcc('R', 'G', 'G', 'B'),
    kFormatGRBG8 = __fourcc('G', 'R', 'B', 'G'),
    kFormatGBRG8 = __fourcc('G', 'B', 'R', 'G'),
    kFormatBGGR8 = __fourcc('B', 'A', '8', '1'),

    kFormatRGGB10 = __fourcc('R', 'G', '1', '0'),
    kFormatGRBG10 = __fourcc('B', 'A', '1', '0'),
    kFormatGBRG10 = __fourcc('G', 'B', '1', '0'),
    kFormatBGGR10 = __fourcc('B', 'G', '1', '0'),

    kFormatRGGB12 = __fourcc('R', 'G', '1', '2'),
    kFormatGRBG12 = __fourcc('G', 'R', '1', '2'),
    kFormatGBRG12 = __fourcc('G', 'B', '1', '2'),
    kFormatBGGR12 = __fourcc('B', 'A', '1', '2'),

    kFormatInvalid = UINT_MAX,
};

RVCAM_EXPORT class PixelFormat {
public:
    constexpr PixelFormat() : fourcc_(0), modifier_(0) {}
    constexpr PixelFormat(uint32_t fourcc, uint32_t modifier = 0) :
          fourcc_(fourcc), modifier_(modifier) {}
    ~PixelFormat() = default;

    // bool operator==(const PixelFormat& other) const;
    // bool operator!=(const PixelFormat& other) const { return !(*this == other); }
    // bool operator<(const PixelFormat& other) const;

    constexpr bool isValid() const { return fourcc_ != 0; }

    constexpr operator uint32_t() const { return fourcc_; }
    constexpr uint32_t fourcc() const { return fourcc_; }
    constexpr uint64_t modifier() const { return modifier_; }

    // std::string toString() const;

    // static PixelFormat fromString(const std::string& name);

private:
    uint32_t fourcc_;
    uint64_t modifier_;
};

uint32_t FourccFormatToHalFormat(FourccFormat fmt);
uint32_t FourccFormatToRgaFormat(FourccFormat fmt);
uint32_t FourccFormatToDrmFormat(FourccFormat fmt);

FourccFormat HalFormatToFourccFormat(uint32_t hal_fmt, uint8_t is_ycrcb, uint8_t chroma_step);
FourccFormat RgaFormatToFourccFormat(uint32_t rga_fmt);
FourccFormat DrmFormatToFourccFormat(uint32_t drm_fmt);

}  // namespace rvcam
}  // namespace rockchip

#endif
