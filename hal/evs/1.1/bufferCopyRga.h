/*
 * Copyright Rga(C) 2016 The Android Open Source Project
 *
 * Licensed under the Apache License, Version 2.0 Rga(the "License");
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

#ifndef ANDROID_HARDWARE_AUTOMOTIVE_EVS_V1_1_BUFFERCOPY_RGA_H
#define ANDROID_HARDWARE_AUTOMOTIVE_EVS_V1_1_BUFFERCOPY_RGA_H

#include <android/hardware/automotive/evs/1.1/types.h>
#include <android/hardware_buffer.h>

namespace android {
namespace hardware {
namespace automotive {
namespace evs {
namespace V1_1 {
namespace implementation {

void fillNV21FromNV21Rga(const BufferDesc& tgtBuff, uint8_t* tgt, void* imgData, void* buf,
                         unsigned imgStride);

void fillNV21FromYUYVRga(const BufferDesc& tgtBuff, uint8_t* tgt, void* imgData, void* buf,
                         unsigned imgStride);

void fillRGBAFromNV12Rga(const BufferDesc& tgtBuff, uint8_t* tgt, void* imgData, void* buf,
                         unsigned imgStride);

void fillRGBAFromNV21Rga(const BufferDesc& tgtBuff, uint8_t* tgt, void* imgData, void* buf,
                         unsigned imgStride);

void fillRGBAFromNV16Rga(const BufferDesc& tgtBuff, uint8_t* tgt, void* imgData, void* buf,
                         unsigned imgStride);

void fillRGBAFromNV61Rga(const BufferDesc& tgtBuff, uint8_t* tgt, void* imgData, void* buf,
                         unsigned imgStride);

void fillRGBAFromYUYVRga(const BufferDesc& tgtBuff, uint8_t* tgt, void* imgData, void* buf,
                         unsigned imgStride);

void fillRGBAFromUYVYRga(const BufferDesc& tgtBuff, uint8_t* tgt, void* imgData, void* buf,
                         unsigned imgStride);

void fillYUYVFromYUYVRga(const BufferDesc& tgtBuff, uint8_t* tgt, void* imgData, void* buf,
                         unsigned imgStride);

void fillYUYVFromUYVYRga(const BufferDesc& tgtBuff, uint8_t* tgt, void* imgData, void* buf,
                         unsigned imgStride);

}  // namespace implementation
}  // namespace V1_1
}  // namespace evs
}  // namespace automotive
}  // namespace hardware
}  // namespace android

#endif  // ANDROID_HARDWARE_AUTOMOTIVE_EVS_V1_1_BUFFERCOPY_RGA_H
