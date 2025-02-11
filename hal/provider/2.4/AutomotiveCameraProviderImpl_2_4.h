/*
 * Copyright (C) 2018 The Android Open Source Project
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

#ifndef ANDROID_HARDWARE_CAMERA_PROVIDER_V2_4_AUTOMOTIVECAMERAPROVIDER_H
#define ANDROID_HARDWARE_CAMERA_PROVIDER_V2_4_AUTOMOTIVECAMERAPROVIDER_H

#include "AutomotiveCameraProvider_2_4.h"

#include <hidl/MQDescriptor.h>
#include <hidl/Status.h>
#include <rvcam/rvcam_api.h>
#include <utils/Mutex.h>
#include <utils/Thread.h>

#include <string>
#include <unordered_map>
#include <unordered_set>

namespace android {
namespace hardware {
namespace camera {
namespace provider {
namespace V2_4 {
namespace implementation {

using ::android::Mutex;
using ::android::sp;
using ::android::hardware::hidl_string;
using ::android::hardware::hidl_vec;
using ::android::hardware::Return;
using ::android::hardware::Void;
using ::android::hardware::camera::common::V1_0::CameraDeviceStatus;
using ::android::hardware::camera::common::V1_0::Status;
using ::android::hardware::camera::common::V1_0::VendorTagSection;
using ::android::hardware::camera::provider::V2_4::ICameraProvider;
using ::android::hardware::camera::provider::V2_4::ICameraProviderCallback;

/**
 * The implementation of external webcam CameraProvider 2.4, separated
 * from the HIDL interface layer to allow for implementation reuse by later
 * provider versions.
 *
 * This camera provider supports standard UVC webcameras via the Linux V4L2
 * UVC driver.
 */
struct AutomotiveCameraProviderImpl_2_4 {
    AutomotiveCameraProviderImpl_2_4();
    ~AutomotiveCameraProviderImpl_2_4();

    // Caller must use this method to check if CameraProvider ctor failed
    bool isInitFailed() { return false; }

    // Methods from ::android::hardware::camera::provider::V2_4::ICameraProvider follow.
    Return<Status> setCallback(const sp<ICameraProviderCallback>& callback);
    Return<void> getVendorTags(ICameraProvider::getVendorTags_cb _hidl_cb);
    Return<void> getCameraIdList(ICameraProvider::getCameraIdList_cb _hidl_cb);
    Return<void> isSetTorchModeSupported(ICameraProvider::isSetTorchModeSupported_cb _hidl_cb);
    Return<void> getCameraDeviceInterface_V1_x(const hidl_string&,
                                               ICameraProvider::getCameraDeviceInterface_V1_x_cb);
    Return<void> getCameraDeviceInterface_V3_x(const hidl_string&,
                                               ICameraProvider::getCameraDeviceInterface_V3_x_cb);

    const void* getConfig();
    void rvcamEventCallbackImpl(int stream_id, rvcam_event_t event_id,
                                rvcam_event_payload_t* p_payload);

private:
    void addExternalCamera(std::string deviceName);

    void deviceAdded(const char* devName);

    void deviceRemoved(const char* devName);

    class HotplugThread : public android::Thread {
    public:
        explicit HotplugThread(AutomotiveCameraProviderImpl_2_4* parent);
        ~HotplugThread();

        bool threadLoop() override;

    private:
        AutomotiveCameraProviderImpl_2_4* mParent = nullptr;
        const std::unordered_set<std::string> mInternalDevices;
    };

    Mutex mLock;
    sp<ICameraProviderCallback> mCallbacks = nullptr;
    std::unordered_map<std::string, CameraDeviceStatus> mCameraStatusMap;  // camera id -> status
    HotplugThread mHotPlugThread;
    int mPreferredHal3MinorVersion;

    // RVCAM middleware
    int rvcamInit();
    void rvcamDeInit();
    int rvcamQueryInputs(AutomotiveCameraProviderImpl_2_4* provider,
                         const std::unordered_set<std::string> ignored_devices);
    void rvcamSetEventCallback();

    std::mutex mInitStatusLock;
    bool mRvcamInitialized{false};

    uint32_t mNumRvcamInputs{0};
};

}  // namespace implementation
}  // namespace V2_4
}  // namespace provider
}  // namespace camera
}  // namespace hardware
}  // namespace android

#endif  // ANDROID_HARDWARE_CAMERA_PROVIDER_V2_4_EXTCAMERAPROVIDER_H
