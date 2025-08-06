/*
 * Copyright (C) 2022 The Android Open Source Project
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

#define LOG_TAG "AutCamPrvdr"
// #define LOG_NDEBUG 0

#include "AutomotiveCameraProvider.h"

#include <aidl/android/hardware/camera/common/Status.h>
#include <cutils/properties.h>
#include <linux/videodev2.h>
#include <log/log.h>
#include <rvcam/rvcam_api.h>

#include <convert.h>
#include <sys/inotify.h>

#include <regex>

using android::hardware::camera::provider::implementation::AutomotiveCameraProvider;
namespace detail {
void rvcamEventCallback(rvcam_hndl_t ctx, int stream_id, rvcam_event_t event_id,
                        rvcam_event_payload_t* p_payload) {
    AutomotiveCameraProvider* provider = static_cast<AutomotiveCameraProvider*>(ctx);
    if (!provider) {
        ALOGE("has no provider pointer, something went wrong!");
        return;
    } else {
        provider->rvcamEventCallbackImpl(stream_id, event_id, p_payload);
    }
}
}  // namespace detail

namespace android {
namespace hardware {
namespace camera {
namespace provider {
namespace implementation {

using ::aidl::android::hardware::camera::common::Status;
using ::android::hardware::camera::automotive::common::ExternalCameraConfig;
using ::android::hardware::camera::device::implementation::AutomotiveCameraDevice;
using ::android::hardware::camera::device::implementation::fromStatus;

namespace {
// "device@<version>/automotive/<id>"
const std::regex kDeviceNameRE("device@([0-9]+\\.[0-9]+)/automotive/(.+)");
const int kMaxDevicePathLen = 256;
constexpr char kDevicePath[] = "/dev/";
constexpr char kPrefix[] = "video";
constexpr int kPrefixLen = sizeof(kPrefix) - 1;
constexpr int kDevicePrefixLen = sizeof(kDevicePath) + kPrefixLen - 1;
std::vector<rvcam_input_t> mRvcamInputList{};

bool matchDeviceName(int cameraIdOffset, const std::string& deviceName, std::string* deviceVersion,
                     std::string* cameraDevicePath) {
    std::smatch sm;
    if (std::regex_match(deviceName, sm, kDeviceNameRE)) {
        if (deviceVersion != nullptr) {
            *deviceVersion = sm[1];
        }
        if (cameraDevicePath != nullptr) {
            *cameraDevicePath = "/dev/video" + std::to_string(std::stoi(sm[2]) - cameraIdOffset);
        }
        return true;
    }
    return false;
}
}  // namespace

AutomotiveCameraProvider::AutomotiveCameraProvider() : mCfg(ExternalCameraConfig::loadFromCfg()) {
    mHotPlugThread = std::make_shared<HotplugThread>(this);
    mHotPlugThread->run();
}

AutomotiveCameraProvider::~AutomotiveCameraProvider() {
    mHotPlugThread->requestExitAndWait();
    rvcamDeInit();
}

void AutomotiveCameraProvider::rvcamEventCallbackImpl(int stream_id, rvcam_event_t event_id,
                                                      rvcam_event_payload_t* p_payload) {
    ALOGV("Received event callback, event id %d", event_id);

    if (event_id == RVCAM_EVENT_INPUT_SIGNAL) {
        char camera_name[20];
        rvcam_input_signal_t signal = static_cast<rvcam_input_signal_t>(p_payload->uint_payload);
        snprintf(camera_name, sizeof(camera_name), "/dev/video%d", stream_id);
        if (mCfg.mInternalDevices.count(std::to_string(stream_id)) == 0) {
            if (signal == RVCAM_INPUT_SIGNAL_LOST) {
                deviceRemoved(camera_name);
            } else {
                deviceAdded(camera_name);
            }
        }
    }
}

ndk::ScopedAStatus AutomotiveCameraProvider::setCallback(
        const std::shared_ptr<ICameraProviderCallback>& in_callback) {
    {
        Mutex::Autolock _l(mLock);
        mCallback = in_callback;
    }

    if (mCallback == nullptr) {
        return fromStatus(Status::OK);
    }

    for (const auto& pair : mCameraStatusMap) {
        mCallback->cameraDeviceStatusChange(pair.first, pair.second);
    }
    return fromStatus(Status::OK);
}

ndk::ScopedAStatus AutomotiveCameraProvider::getVendorTags(
        std::vector<VendorTagSection>* _aidl_return) {
    if (_aidl_return == nullptr) {
        return fromStatus(Status::ILLEGAL_ARGUMENT);
    }
    // No vendor tag support for USB camera
    *_aidl_return = {};
    return fromStatus(Status::OK);
}

ndk::ScopedAStatus AutomotiveCameraProvider::getCameraIdList(
        std::vector<std::string>* _aidl_return) {
    if (_aidl_return == nullptr) {
        return fromStatus(Status::ILLEGAL_ARGUMENT);
    }
    // External camera HAL always report 0 camera, and extra cameras
    // are just reported via cameraDeviceStatusChange callbacks
    *_aidl_return = {};
    return fromStatus(Status::OK);
}

ndk::ScopedAStatus AutomotiveCameraProvider::getCameraDeviceInterface(
        const std::string& in_cameraDeviceName, std::shared_ptr<ICameraDevice>* _aidl_return) {
    if (_aidl_return == nullptr) {
        return fromStatus(Status::ILLEGAL_ARGUMENT);
    }
    std::string cameraDevicePath, deviceVersion;
    bool match = matchDeviceName(mCfg.cameraIdOffset, in_cameraDeviceName, &deviceVersion,
                                 &cameraDevicePath);

    if (!match) {
        *_aidl_return = nullptr;
        return fromStatus(Status::ILLEGAL_ARGUMENT);
    }

    if (mCameraStatusMap.count(in_cameraDeviceName) == 0 ||
        mCameraStatusMap[in_cameraDeviceName] != CameraDeviceStatus::PRESENT) {
        *_aidl_return = nullptr;
        return fromStatus(Status::ILLEGAL_ARGUMENT);
    }

    ALOGV("Constructing automotive camera device");
    std::shared_ptr<AutomotiveCameraDevice> deviceImpl =
            ndk::SharedRefBase::make<AutomotiveCameraDevice>(cameraDevicePath, mCfg);
    if (deviceImpl == nullptr || deviceImpl->isInitFailed()) {
        ALOGE("%s: camera device %s init failed!", __FUNCTION__, cameraDevicePath.c_str());
        *_aidl_return = nullptr;
        return fromStatus(Status::INTERNAL_ERROR);
    }

    IF_ALOGV() {
        int interfaceVersion;
        deviceImpl->getInterfaceVersion(&interfaceVersion);
        ALOGV("%s: device interface version: %d", __FUNCTION__, interfaceVersion);
    }

    *_aidl_return = deviceImpl;
    return fromStatus(Status::OK);
}

ndk::ScopedAStatus AutomotiveCameraProvider::notifyDeviceStateChange(int64_t) {
    return fromStatus(Status::OK);
}

ndk::ScopedAStatus AutomotiveCameraProvider::getConcurrentCameraIds(
        std::vector<ConcurrentCameraIdCombination>* _aidl_return) {
    if (_aidl_return == nullptr) {
        return fromStatus(Status::ILLEGAL_ARGUMENT);
    }
    *_aidl_return = {};
    return fromStatus(Status::OK);
}

ndk::ScopedAStatus AutomotiveCameraProvider::isConcurrentStreamCombinationSupported(
        const std::vector<CameraIdAndStreamCombination>&, bool* _aidl_return) {
    if (_aidl_return == nullptr) {
        return fromStatus(Status::ILLEGAL_ARGUMENT);
    }
    // No concurrent stream combinations are supported
    *_aidl_return = false;
    return fromStatus(Status::OK);
}

void AutomotiveCameraProvider::addExternalCamera(std::string deviceName) {
    ALOGV("%s: AutCam: adding %s to Automotive Camera HAL!", __FUNCTION__, deviceName.c_str());
    Mutex::Autolock _l(mLock);
    mCameraStatusMap[deviceName] = CameraDeviceStatus::PRESENT;
    if (mCallback != nullptr) {
        mCallback->cameraDeviceStatusChange(deviceName, CameraDeviceStatus::PRESENT);
    }
}

void AutomotiveCameraProvider::deviceAdded(const char* devName) {
    // See if we can initialize AutomotiveCameraDevice correctly

    std::string deviceName;
    std::string cameraId =
            std::to_string(mCfg.cameraIdOffset + std::atoi(devName + kDevicePrefixLen));
    deviceName = std::string("device@") + AutomotiveCameraDevice::kDeviceVersion + "/automotive/" +
            cameraId;

    if (mCameraStatusMap.count(deviceName) > 0) {
        ALOGE("%s: already adding %s to Automotive Camera HAL!", __FUNCTION__, devName);
        return;
    }

    std::shared_ptr<AutomotiveCameraDevice> deviceImpl =
            ndk::SharedRefBase::make<AutomotiveCameraDevice>(devName, mCfg);
    if (deviceImpl == nullptr || deviceImpl->isInitFailed()) {
        ALOGW("%s: Attempt to init camera device %s failed!", __FUNCTION__, devName);
        return;
    }
    deviceImpl.reset();
    addExternalCamera(deviceName);
}

void AutomotiveCameraProvider::deviceRemoved(const char* devName) {
    Mutex::Autolock _l(mLock);
    std::string deviceName;
    std::string cameraId =
            std::to_string(mCfg.cameraIdOffset + std::atoi(devName + kDevicePrefixLen));

    deviceName = std::string("device@") + AutomotiveCameraDevice::kDeviceVersion + "/automotive/" +
            cameraId;

    if (mCameraStatusMap.erase(deviceName) == 0) {
        // Unknown device, do not fire callback
        ALOGE("%s: cannot find camera device to remove %s", __FUNCTION__, devName);
        return;
    }
    ALOGV("%s: AutCam: remove %s from Automotive Camera HAL!", __FUNCTION__, devName);

    if (mCallback != nullptr) {
        mCallback->cameraDeviceStatusChange(deviceName, CameraDeviceStatus::NOT_PRESENT);
    }
}

void AutomotiveCameraProvider::updateAttachedCameras() {
    ALOGV("%s start scanning for existing V4L2 devices", __FUNCTION__);

    // Find existing /dev/video* devices
    DIR* devdir = opendir(kDevicePath);
    if (devdir == nullptr) {
        ALOGE("%s: cannot open %s! Exiting threadloop", __FUNCTION__, kDevicePath);
        return;
    }

    struct dirent* de;
    while ((de = readdir(devdir)) != nullptr) {
        // Find automotive v4l devices that's existing before we start watching and add them
        if (!strncmp(kPrefix, de->d_name, kPrefixLen)) {
            std::string deviceId(de->d_name + kPrefixLen);
            if (mCfg.mInternalDevices.count(deviceId) == 0) {
                ALOGV("Non-internal v4l device %s found", de->d_name);
                char v4l2DevicePath[kMaxDevicePathLen];
                snprintf(v4l2DevicePath, kMaxDevicePathLen, "%s%s", kDevicePath, de->d_name);
                deviceAdded(v4l2DevicePath);
            }
        }
    }
    closedir(devdir);
}

// Start AutomotiveCameraProvider::HotplugThread functions

AutomotiveCameraProvider::HotplugThread::HotplugThread(AutomotiveCameraProvider* parent) :
      mParent(parent), mInternalDevices(parent->mCfg.mInternalDevices) {}

AutomotiveCameraProvider::HotplugThread::~HotplugThread() {
    // Clean up inotify descriptor if needed.
    if (mINotifyFD >= 0) {
        close(mINotifyFD);
    }
}

bool AutomotiveCameraProvider::HotplugThread::initialize() {
    // Update existing cameras
    mParent->updateAttachedCameras();

    // Set up non-blocking fd. The threadLoop will be responsible for polling read at the
    // desired frequency
    mINotifyFD = inotify_init();
    if (mINotifyFD < 0) {
        ALOGE("%s: inotify init failed! Exiting threadloop", __FUNCTION__);
        return false;
    }

    // Start watching /dev/ directory for created and deleted files
    mWd = inotify_add_watch(mINotifyFD, kDevicePath, IN_CREATE | IN_DELETE);
    if (mWd < 0) {
        ALOGE("%s: inotify add watch failed! Exiting threadloop", __FUNCTION__);
        return false;
    }

    mPollFd = {.fd = mINotifyFD, .events = POLLIN};

    mIsInitialized = true;
    return true;
}

bool AutomotiveCameraProvider::HotplugThread::threadLoop() {
    // Find existing /dev/video* devices
    mParent->rvcamInit();
    mParent->rvcamSetEventCallback();
    mParent->rvcamQueryInputs(mParent, mInternalDevices);
    // mParent->rvcamDeInit();

    ALOGI("%s start monitoring new RVCAM devices", __FUNCTION__);

    bool done = false;
    char camera_name[20];
    while (!done) {
        sleep(1);
    }

    return true;
}

int AutomotiveCameraProvider::rvcamInit() {
    int ret = 0;
    rvcam_init_t rvcam_init = {};
    rvcam_init.version = 0x10;
    rvcam_init.debug_tag = const_cast<char*>("provider_client");
    rvcam_init.reserved[0] = 22; /* for rpmsg endpoint */
    rvcam_init.timeout = 5 * 1000;  // 5 seconds timeout
    std::unique_lock<std::mutex> lock(mInitStatusLock);
    if (!mRvcamInitialized) {
        ret = rvcam_initialize(&rvcam_init);
        if (ret)
            mRvcamInitialized = false;
        else
            mRvcamInitialized = true;
    }
    lock.unlock();

    return ret;
}

void AutomotiveCameraProvider::rvcamDeInit() {
    std::unique_lock<std::mutex> lock(mInitStatusLock);
    if (mRvcamInitialized) {
        rvcam_uninitialize();
        mRvcamInitialized = false;
    }
    lock.unlock();
}

int AutomotiveCameraProvider::rvcamQueryInputs(
        AutomotiveCameraProvider* provider, const std::unordered_set<std::string> ignored_devices) {
    unsigned captureCount = 0;
    char camera_name[20];
    unsigned int queryNumInputs = 0;
    int i, ret = 0;

    ret = rvcam_query_inputs(NULL, 0, &queryNumInputs);
    if (OK != ret || queryNumInputs == 0) {
        ALOGE("Failed rvcam_query_inputs number of inputs=%d ret=%d", queryNumInputs, ret);
        mRvcamInputList.clear();
    } else {
        mRvcamInputList.resize(queryNumInputs);
        ret = rvcam_query_inputs(mRvcamInputList.data(), queryNumInputs, &mNumRvcamInputs);
        if (OK != ret || mNumRvcamInputs != queryNumInputs) {
            ALOGE("Failed rvcam_query_inputs with ret %d", ret);
        } else {
            ALOGE("--- RVCAM Queried Inputs ----");
            for (i = 0; i < static_cast<int>(mNumRvcamInputs); i++) {
                ALOGI("%d input_id=%d res=%dX%d fmt=%x", i, mRvcamInputList[i].vir_id,
                      mRvcamInputList[i].res[0].width, mRvcamInputList[i].res[0].height,
                      mRvcamInputList[i].color_fmt[0]);

                // Currently we support only standard cameras
                if (mRvcamInputList[i].phy_id > 6) continue;

                snprintf(camera_name, sizeof(camera_name), "/dev/video%d",
                         mRvcamInputList[i].vir_id);
                if (ignored_devices.count(std::to_string(mRvcamInputList[i].vir_id)) == 0) {
                    provider->deviceAdded(camera_name);
                    captureCount++;
                }
            }
        }
    }
    ALOGI("Found %d qualified video capture devices found", captureCount);
    return ret;
}

void AutomotiveCameraProvider::rvcamSetEventCallback() {
    rvcam_param_value_t param_value;
    rvcam_event_cb_info_t info;
    info.cb = static_cast<rvcam_event_cb_t>(detail::rvcamEventCallback);
    info.ctx = static_cast<rvcam_hndl_t>(this);
    param_value.ptr_value = reinterpret_cast<void*>(&info);

    auto ret = rvcam_s_param(NULL, RVCAM_PARAM_HOTPLUG_CB, &param_value);
    if (ret != OK) {
        ALOGE("rvcam set hotplug callback failed");
    }
}

// End AutomotiveCameraProvider::HotplugThread functions

}  // namespace implementation
}  // namespace provider
}  // namespace camera
}  // namespace hardware
}  // namespace android
