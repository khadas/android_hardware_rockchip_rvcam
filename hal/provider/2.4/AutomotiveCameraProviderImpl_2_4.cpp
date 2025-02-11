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

#define LOG_TAG "AutomotiveCamPrvdr@2.4-automotive"
// #define LOG_NDEBUG 0
#include "AutomotiveCameraProviderImpl_2_4.h"

#include "AutomotiveCameraDevice_3_4.h"
#include "AutomotiveCameraDevice_3_5.h"
#include "AutomotiveCameraUtils_3_4.h"

#include <cutils/properties.h>
#include <linux/videodev2.h>
#include <log/log.h>

#include <errno.h>
#include <sys/inotify.h>

#include <regex>

using android::hardware::camera::provider::V2_4::implementation::AutomotiveCameraProviderImpl_2_4;
namespace detail {
void rvcamEventCallback(rvcam_hndl_t ctx, int stream_id, rvcam_event_t event_id,
                        rvcam_event_payload_t* p_payload) {
    AutomotiveCameraProviderImpl_2_4* provider =
            static_cast<AutomotiveCameraProviderImpl_2_4*>(ctx);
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
namespace V2_4 {
namespace implementation {

template struct CameraProvider<AutomotiveCameraProviderImpl_2_4>;

namespace {

using ::android::hardware::camera::automotive::common::ExternalCameraConfig;

// "device@<version>/automotive/<id>"
const std::regex kDeviceNameRE("device@([0-9]+\\.[0-9]+)/automotive/(.+)");
constexpr char kPrefix[] = "/dev/video";
constexpr int kPrefixLen = sizeof(kPrefix) - 1;
constexpr int kDevicePrefixLen = kPrefixLen;
const char* kDefaultCfgPath = "/vendor/etc/automotive_camera_config.xml";
const ExternalCameraConfig mCfg(ExternalCameraConfig::loadFromCfg(kDefaultCfgPath));
std::vector<rvcam_input_t> mRvcamInputList{};

bool matchDeviceName(int cameraIdOffset, const hidl_string& deviceName, std::string* deviceVersion,
                     std::string* cameraDevicePath) {
    std::string deviceNameStd(deviceName.c_str());
    std::smatch sm;
    if (std::regex_match(deviceNameStd, sm, kDeviceNameRE)) {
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

}  // anonymous namespace

AutomotiveCameraProviderImpl_2_4::AutomotiveCameraProviderImpl_2_4() : mHotPlugThread(this) {
    mHotPlugThread.run("AutomotiveCamHotPlug", PRIORITY_BACKGROUND);

    mPreferredHal3MinorVersion =
            property_get_int32("ro.vendor.camera.external.hal3TrebleMinorVersion", 5);
    ALOGV("Preferred HAL 3 minor version is %d", mPreferredHal3MinorVersion);
    switch (mPreferredHal3MinorVersion) {
        case 4:
        case 5:
            // OK
            break;
        default:
            ALOGW("Unknown minor camera device HAL version %d in property "
                  "'camera.external.hal3TrebleMinorVersion', defaulting to 5",
                  mPreferredHal3MinorVersion);
            mPreferredHal3MinorVersion = 5;
    }
}

const void* AutomotiveCameraProviderImpl_2_4::getConfig() {
    return reinterpret_cast<const void*>(&mCfg);
}

void AutomotiveCameraProviderImpl_2_4::rvcamEventCallbackImpl(int stream_id, rvcam_event_t event_id,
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

AutomotiveCameraProviderImpl_2_4::~AutomotiveCameraProviderImpl_2_4() {
    mHotPlugThread.requestExit();
}

Return<Status> AutomotiveCameraProviderImpl_2_4::setCallback(
        const sp<ICameraProviderCallback>& callback) {
    {
        Mutex::Autolock _l(mLock);
        mCallbacks = callback;
    }
    if (mCallbacks == nullptr) {
        return Status::OK;
    }
    // Send a callback for all devices to initialize
    {
        for (const auto& pair : mCameraStatusMap) {
            mCallbacks->cameraDeviceStatusChange(pair.first, pair.second);
        }
    }

    return Status::OK;
}

Return<void> AutomotiveCameraProviderImpl_2_4::getVendorTags(
        ICameraProvider::getVendorTags_cb _hidl_cb) {
    // No vendor tag support for USB camera
    hidl_vec<VendorTagSection> zeroSections;
    _hidl_cb(Status::OK, zeroSections);
    return Void();
}

Return<void> AutomotiveCameraProviderImpl_2_4::getCameraIdList(
        ICameraProvider::getCameraIdList_cb _hidl_cb) {
    // External camera HAL always report 0 camera, and extra cameras
    // are just reported via cameraDeviceStatusChange callbacks
    hidl_vec<hidl_string> hidlDeviceNameList;
    _hidl_cb(Status::OK, hidlDeviceNameList);
    return Void();
}

Return<void> AutomotiveCameraProviderImpl_2_4::isSetTorchModeSupported(
        ICameraProvider::isSetTorchModeSupported_cb _hidl_cb) {
    // setTorchMode API is supported, though right now no external camera device
    // has a flash unit.
    _hidl_cb(Status::OK, true);
    return Void();
}

Return<void> AutomotiveCameraProviderImpl_2_4::getCameraDeviceInterface_V1_x(
        const hidl_string&, ICameraProvider::getCameraDeviceInterface_V1_x_cb _hidl_cb) {
    // External Camera HAL does not support HAL1
    _hidl_cb(Status::OPERATION_NOT_SUPPORTED, nullptr);
    return Void();
}

Return<void> AutomotiveCameraProviderImpl_2_4::getCameraDeviceInterface_V3_x(
        const hidl_string& cameraDeviceName,
        ICameraProvider::getCameraDeviceInterface_V3_x_cb _hidl_cb) {
    std::string cameraDevicePath, deviceVersion;
    bool match = matchDeviceName(mCfg.cameraIdOffset, cameraDeviceName, &deviceVersion,
                                 &cameraDevicePath);
    if (!match) {
        _hidl_cb(Status::ILLEGAL_ARGUMENT, nullptr);
        return Void();
    }

    if (mCameraStatusMap.count(cameraDeviceName) == 0 ||
        mCameraStatusMap[cameraDeviceName] != CameraDeviceStatus::PRESENT) {
        _hidl_cb(Status::ILLEGAL_ARGUMENT, nullptr);
        return Void();
    }

    sp<device::V3_4::implementation::AutomotiveCameraDevice> deviceImpl;
    switch (mPreferredHal3MinorVersion) {
        case 4: {
            ALOGV("Constructing v3.4 automotive camera device");
            deviceImpl = new device::V3_4::implementation::AutomotiveCameraDevice(cameraDevicePath,
                                                                                  mCfg);
            break;
        }
        case 5: {
            ALOGV("Constructing v3.5 automotive camera device");
            deviceImpl = new device::V3_5::implementation::AutomotiveCameraDevice(cameraDevicePath,
                                                                                  mCfg);
            break;
        }
        default:
            ALOGE("%s: Unknown HAL minor version %d!", __FUNCTION__, mPreferredHal3MinorVersion);
            _hidl_cb(Status::INTERNAL_ERROR, nullptr);
            return Void();
    }

    if (deviceImpl == nullptr || deviceImpl->isInitFailed()) {
        ALOGE("%s: camera device %s init failed!", __FUNCTION__, cameraDevicePath.c_str());
        _hidl_cb(Status::INTERNAL_ERROR, nullptr);
        return Void();
    }

    IF_ALOGV() {
        deviceImpl->getInterface()->interfaceChain(
                [](::android::hardware::hidl_vec<::android::hardware::hidl_string> interfaceChain) {
                    ALOGV("Device interface chain:");
                    for (auto iface : interfaceChain) {
                        ALOGV("  %s", iface.c_str());
                    }
                });
    }

    _hidl_cb(Status::OK, deviceImpl->getInterface());

    return Void();
}

void AutomotiveCameraProviderImpl_2_4::addExternalCamera(std::string deviceName) {
    mCameraStatusMap[deviceName] = CameraDeviceStatus::PRESENT;
    if (mCallbacks != nullptr) {
        mCallbacks->cameraDeviceStatusChange(deviceName, CameraDeviceStatus::PRESENT);
    }
    ALOGI("AutCam: adding %s to Automotive Camera HAL!", deviceName.c_str());
}

void AutomotiveCameraProviderImpl_2_4::deviceAdded(const char* devName) {
    // See if we can initialize ExternalCameraDevice correctly
    Mutex::Autolock _l(mLock);
    std::string deviceName;
    std::string cameraId =
            std::to_string(mCfg.cameraIdOffset + std::atoi(devName + kDevicePrefixLen));
    if (mPreferredHal3MinorVersion == 4) {
        deviceName = std::string("device@3.4/automotive/") + cameraId;
    } else if (mPreferredHal3MinorVersion == 5) {
        deviceName = std::string("device@3.5/automotive/") + cameraId;
    } else {
        ALOGE("%s: Unsupported HAL version %d", __FUNCTION__, mPreferredHal3MinorVersion);
    }
    ALOGE("%s: deviceName %s", __FUNCTION__, deviceName.c_str());

    if (mCameraStatusMap.count(deviceName) > 0) {
        ALOGE("%s: already adding %s to Automotive Camera HAL!", __FUNCTION__, deviceName.c_str());
        return;
    }

    sp<device::V3_5::implementation::AutomotiveCameraDevice> deviceImpl =
            new device::V3_5::implementation::AutomotiveCameraDevice(devName, mCfg);
    if (deviceImpl == nullptr || deviceImpl->isInitFailed()) {
        ALOGW("%s: Attempt to init camera device %s failed!", __FUNCTION__, devName);
        return;
    }
    deviceImpl.clear();

    addExternalCamera(deviceName);
    return;
}

void AutomotiveCameraProviderImpl_2_4::deviceRemoved(const char* devName) {
    Mutex::Autolock _l(mLock);
    std::string deviceName;
    std::string cameraId =
            std::to_string(mCfg.cameraIdOffset + std::atoi(devName + kDevicePrefixLen));
    if (mPreferredHal3MinorVersion == 4) {
        deviceName = std::string("device@3.4/automotive/") + cameraId;
    } else if (mPreferredHal3MinorVersion == 5) {
        deviceName = std::string("device@3.5/automotive/") + cameraId;
    } else {
        ALOGE("%s: Unsupported HAL version %d", __FUNCTION__, mPreferredHal3MinorVersion);
    }
    if (mCameraStatusMap.find(deviceName) != mCameraStatusMap.end()) {
        mCameraStatusMap.erase(deviceName);
        if (mCallbacks != nullptr) {
            mCallbacks->cameraDeviceStatusChange(deviceName, CameraDeviceStatus::NOT_PRESENT);
            ALOGV("%s: AutCam: remove %s from Automotive Camera HAL!", __FUNCTION__, devName);
        }
    } else {
        ALOGE("%s: cannot find camera device %s", __FUNCTION__, devName);
    }
}

AutomotiveCameraProviderImpl_2_4::HotplugThread::HotplugThread(
        AutomotiveCameraProviderImpl_2_4* parent) :
      Thread(/*canCallJava*/ false),
      mParent(parent),
      mInternalDevices(reinterpret_cast<const ExternalCameraConfig*>(parent->getConfig())
                               ->mInternalDevices) {}

AutomotiveCameraProviderImpl_2_4::HotplugThread::~HotplugThread() {}

bool AutomotiveCameraProviderImpl_2_4::HotplugThread::threadLoop() {
    // Find existing /dev/video* devices
    mParent->rvcamInit();
    mParent->rvcamSetEventCallback();
    mParent->rvcamQueryInputs(mParent, mInternalDevices);
    mParent->rvcamDeInit();

    ALOGI("%s start monitoring new RVCAM devices", __FUNCTION__);

    bool done = false;
    while (!done) {
        sleep(1);
    }

    return true;
}

int AutomotiveCameraProviderImpl_2_4::rvcamInit() {
    int ret = 0;
    rvcam_init_t rvcam_init = {};
    rvcam_init.version = 0x10;
    rvcam_init.debug_tag = const_cast<char*>("provider_client");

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

void AutomotiveCameraProviderImpl_2_4::rvcamDeInit() {
    std::unique_lock<std::mutex> lock(mInitStatusLock);
    if (mRvcamInitialized) {
        rvcam_uninitialize();
        mRvcamInitialized = false;
    }
    lock.unlock();
}

int AutomotiveCameraProviderImpl_2_4::rvcamQueryInputs(
        AutomotiveCameraProviderImpl_2_4* provider,
        const std::unordered_set<std::string> ignored_devices) {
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
                ALOGE("%d input_id=%d res=%dX%d fmt=%x", i, mRvcamInputList[i].vir_id,
                      mRvcamInputList[i].res[0].width, mRvcamInputList[i].res[0].height,
                      mRvcamInputList[i].color_fmt[0]);

                // Currently we support only standard cameras
                if (mRvcamInputList[i].phy_id > 6) continue;

                snprintf(camera_name, sizeof(camera_name), "/dev/video%d",
                         mRvcamInputList[i].vir_id);
                if (ignored_devices.count(std::to_string(i)) == 0) {
                    provider->deviceAdded(camera_name);
                    captureCount++;
                }
            }
        }
    }
    ALOGI("Found %d qualified video capture devices found", captureCount);
    return ret;
}

void AutomotiveCameraProviderImpl_2_4::rvcamSetEventCallback() {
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

}  // namespace implementation
}  // namespace V2_4
}  // namespace provider
}  // namespace camera
}  // namespace hardware
}  // namespace android
