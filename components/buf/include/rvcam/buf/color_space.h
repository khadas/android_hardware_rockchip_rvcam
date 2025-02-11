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
#ifndef ROCKCHIP_RVCAM_COLOR_SPACE_H
#define ROCKCHIP_RVCAM_COLOR_SPACE_H

#include <rvcam/base/export.h>

#include <stdint.h>

#include <string>

namespace rockchip {
namespace rvcam {

class ColorSpace {
public:
    enum class Primaries { kRaw, kSmte170m, kRec709, kRec2020 };
    enum class TransferFunction { kLinear, kSrgb, kRec709 };
    enum class YCbCrEncoding {
        kNone,
        kBt601,
        kBt709,
        kBt2020,
    };
    enum class Range { kLimit, kFull };

    constexpr ColorSpace(Primaries p, TransferFunction t, YCbCrEncoding e, Range q) :
          primaries_(p), transfer_function_(t), ycbcr_encoding_(e), range_(q) {}

    constexpr Primaries primaries() const { return primaries_; }
    constexpr TransferFunction transferFunction() const { return transfer_function_; }
    constexpr YCbCrEncoding ycbcrEncoding() const { return ycbcr_encoding_; }
    constexpr Range range() const { return range_; }

    static const ColorSpace Raw;
    static const ColorSpace Srgb;
    static const ColorSpace Sycc;
    static const ColorSpace Smpte170m;
    static const ColorSpace Rec709;
    static const ColorSpace Rec2020;

private:
    Primaries primaries_;
    TransferFunction transfer_function_;
    YCbCrEncoding ycbcr_encoding_;
    Range range_;
};

}  // namespace rvcam
}  // namespace rockchip

#endif
