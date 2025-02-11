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

#ifndef ANDROID_HARDWARE_AUTOMOTIVE_EVS_V1_1_EVSGLDISPLAY_H
#define ANDROID_HARDWARE_AUTOMOTIVE_EVS_V1_1_EVSGLDISPLAY_H

#include "GlWrapper.h"

#include <android/frameworks/automotive/display/1.0/IAutomotiveDisplayProxyService.h>
#include <android/hardware/automotive/evs/1.1/IEvsDisplay.h>
#include <ui/GraphicBuffer.h>

#include <thread>

using ::android::hardware::automotive::evs::V1_0::DisplayDesc;
using ::android::hardware::automotive::evs::V1_0::DisplayState;
using ::android::hardware::automotive::evs::V1_0::EvsResult;
using ::android::hardware::automotive::evs::V1_1::IEvsDisplay;
using EvsResult = ::android::hardware::automotive::evs::V1_0::EvsResult;
using BufferDesc_1_0 = ::android::hardware::automotive::evs::V1_0::BufferDesc;
using EvsDisplayState = ::android::hardware::automotive::evs::V1_0::DisplayState;
using android::frameworks::automotive::display::V1_0::IAutomotiveDisplayProxyService;

namespace android {
namespace hardware {
namespace automotive {
namespace evs {
namespace V1_1 {
namespace implementation {

class EvsGlDisplay : public IEvsDisplay {
public:
    // Methods from ::android::hardware::automotive::evs::V1_0::IEvsDisplay follow.
    Return<void> getDisplayInfo(getDisplayInfo_cb _hidl_cb) override;
    Return<EvsResult> setDisplayState(EvsDisplayState state) override;
    Return<EvsDisplayState> getDisplayState() override;
    Return<void> getTargetBuffer(getTargetBuffer_cb _hidl_cb) override;
    Return<EvsResult> returnTargetBufferForDisplay(const BufferDesc_1_0& buffer) override;

    // Methods from ::android::hardware::automotive::evs::V1_1::IEvsDisplay follow.
    Return<void> getDisplayInfo_1_1(getDisplayInfo_1_1_cb _info_cb) override;

    // Implementation details
    EvsGlDisplay(sp<IAutomotiveDisplayProxyService> pWindowService, uint64_t displayId);
    virtual ~EvsGlDisplay() override;

    void forceShutdown();  // This gets called if another caller "steals" ownership of the display

private:
    // A graphics buffer into which we'll store images.  This member variable
    // will be protected by semaphores.
    struct BufferRecord {
        BufferDesc_1_0 description;
        int fingerprint;
    } mBuffer;

    // State of a rendering thread
    enum RenderThreadStates {
        STOPPED = 0,
        STOPPING = 1,
        RUN = 2,
    };

    DisplayDesc mInfo = {};
    EvsDisplayState mRequestedState GUARDED_BY(mLock) = EvsDisplayState::NOT_VISIBLE;
    GlWrapper mGlWrapper;
    mutable std::mutex mLock;

    // This tells us whether or not our buffer is in use.  Protected by
    // semaphores.
    bool mBufferBusy = false;

    sp<IAutomotiveDisplayProxyService> mDisplayProxy;
    uint64_t mDisplayId;

    // Variables to synchronize a rendering thread w/ main and binder threads
    std::thread mRenderThread;
    RenderThreadStates mState GUARDED_BY(mLock) = STOPPED;
    bool mBufferReady = false;
    void renderFrames();
    bool initializeGlContextLocked() REQUIRES(mLock);

    std::condition_variable mBufferReadyToUse;
    std::condition_variable mBufferReadyToRender;
    std::condition_variable mBufferDone;
};

}  // namespace implementation
}  // namespace V1_1
}  // namespace evs
}  // namespace automotive
}  // namespace hardware
}  // namespace android

#endif  // ANDROID_HARDWARE_AUTOMOTIVE_EVS_V1_0_EVSGLDISPLAY_H
