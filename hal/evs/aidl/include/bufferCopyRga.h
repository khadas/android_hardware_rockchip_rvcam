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

#ifndef CPP_EVS_SAMPLEDRIVER_AIDL_INCLUDE_BUFFERCOPYRGA_H
#define CPP_EVS_SAMPLEDRIVER_AIDL_INCLUDE_BUFFERCOPYRGA_H

#include <aidl/android/hardware/automotive/evs/BufferDesc.h>
#include <android/hardware_buffer.h>

namespace aidl::android::hardware::automotive::evs::implementation {

void fillNV21FromNV21Rga(const ::aidl::android::hardware::automotive::evs::BufferDesc& tgtBuff,
                         uint8_t* tgt, void* imgData, unsigned imgStride);

void fillNV21FromYUYVRga(const ::aidl::android::hardware::automotive::evs::BufferDesc& tgtBuff,
                         uint8_t* tgt, void* imgData, unsigned imgStride);

void fillRGBAFromYUYVRga(const ::aidl::android::hardware::automotive::evs::BufferDesc& tgtBuff,
                         uint8_t* tgt, void* imgData, unsigned imgStride);

void fillRGBAFromUYVYRga(const ::aidl::android::hardware::automotive::evs::BufferDesc& tgtBuff,
                         uint8_t* tgt, void* imgData, unsigned imgStride);

void fillRGBAFromNV12Rga(const ::aidl::android::hardware::automotive::evs::BufferDesc& tgtBuff,
                         uint8_t* tgt, void* imgData, unsigned imgStride);

void fillRGBAFromNV21Rga(const ::aidl::android::hardware::automotive::evs::BufferDesc& tgtBuff,
                         uint8_t* tgt, void* imgData, unsigned imgStride);

void fillRGBAFromNV16Rga(const ::aidl::android::hardware::automotive::evs::BufferDesc& tgtBuff,
                         uint8_t* tgt, void* imgData, unsigned imgStride);

void fillRGBAFromNV61Rga(const ::aidl::android::hardware::automotive::evs::BufferDesc& tgtBuff,
                         uint8_t* tgt, void* imgData, unsigned imgStride);

void fillYUYVFromYUYVRga(const ::aidl::android::hardware::automotive::evs::BufferDesc& tgtBuff,
                         uint8_t* tgt, void* imgData, unsigned imgStride);

void fillYUYVFromUYVYRga(const ::aidl::android::hardware::automotive::evs::BufferDesc& tgtBuff,
                         uint8_t* tgt, void* imgData, unsigned imgStride);

}  // namespace aidl::android::hardware::automotive::evs::implementation

#endif  // CPP_EVS_SAMPLEDRIVER_AIDL_INCLUDE_BUFFERCOPYRGA_H
