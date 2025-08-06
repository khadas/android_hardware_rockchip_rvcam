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

#define LOG_TAG "AutCamDevSsn"
// #define LOG_NDEBUG 0
#define ATRACE_TAG ATRACE_TAG_CAMERA
#include "AutomotiveCameraDeviceSession.h"

#include <aidl/android/hardware/camera/device/CameraBlob.h>
#include <aidl/android/hardware/camera/device/CameraBlobId.h>
#include <aidl/android/hardware/camera/device/ErrorMsg.h>
#include <aidl/android/hardware/camera/device/ShutterMsg.h>
#include <aidl/android/hardware/camera/device/StreamBufferRet.h>
#include <aidl/android/hardware/camera/device/StreamBuffersVal.h>
#include <aidl/android/hardware/camera/device/StreamConfigurationMode.h>
#include <aidl/android/hardware/camera/device/StreamRotation.h>
#include <aidl/android/hardware/camera/device/StreamType.h>
#include <aidl/android/hardware/graphics/common/Dataspace.h>
#include <aidlcommonsupport/NativeHandle.h>
#include <cutils/properties.h>
#include <linux/videodev2.h>
#include <log/log.h>
#include <rvcam/rvcam_api.h>
#include <sync/sync.h>
#include <utils/Trace.h>
#include <ui/Rect.h>
#include <AutomotiveCameraOfflineSession.h>
#include <Exif.h>
#include <convert.h>

#include <deque>

#define HAVE_JPEG  // required for libyuv.h to export MJPEG decode APIs
#include <libyuv/convert.h>

#include <libyuv.h>

#define CAMERA_ATRACE_BEGIN_WITH_PARAM(format, ...) CameraAtraceBeginWithParam(format, __VA_ARGS__)
#define CAMERA_ATRACE_BEGIN() ATRACE_BEGIN(name)
#define CAMERA_ATRACE_END() ATRACE_END()

using android::hardware::camera::device::implementation::AutomotiveCameraDeviceSession;
namespace detail {
#if 0
void rvcamEventCallback(rvcam_hndl_t hndl, rvcam_hndl_t ctx, rvcam_event_t event_id,
                        rvcam_event_payload_t* p_payload) {

    ::rockchip::rvcam::HidlClient* client = reinterpret_cast<::rockchip::rvcam::HidlClient*>(hndl);
    int stream_id = client->GetStreamId();
    AutomotiveCameraDeviceSession* cam = static_cast<AutomotiveCameraDeviceSession*>(ctx);
    if (!cam) {
        ALOGE("stream %d has no camera pointer, something went wrong!", stream_id);
        return;
    } else {
        cam->rvcamCallbackImpl(stream_id, event_id, p_payload);
    }
}
#endif

}  // namespace detail

namespace android {
namespace hardware {
namespace camera {
namespace device {
namespace implementation {

using std::literals::chrono_literals::operator""s;

#define ALIGN(value, x) ((value + (x - 1)) & (~(x - 1)))
#define EXIF_DEF_RESOLUTION_NUM 72

namespace {

// Size of request/result metadata fast message queue. Change to 0 to always use hwbinder buffer.
static constexpr size_t kMetadataMsgQueueSize = 1 << 18 /* 256kB */;

const int kBadFramesAfterStreamOn = 1;  // drop x frames after streamOn to get rid of some initial
                                        // bad frames. TODO: develop a better bad frame detection
                                        // method
constexpr int MAX_RETRY = 15;  // Allow retry some ioctl failures a few times to account for some
                               // webcam showing temporarily ioctl failures.
constexpr int IOCTL_RETRY_SLEEP_US = 33000;  // 33ms * MAX_RETRY = 0.5 seconds

// Constants for tryLock during dumpstate
static constexpr int kDumpLockRetries = 50;
static constexpr int kDumpLockSleep = 60000;

bool tryLock(Mutex& mutex) {
    bool locked = false;
    for (int i = 0; i < kDumpLockRetries; ++i) {
        if (mutex.tryLock() == NO_ERROR) {
            locked = true;
            break;
        }
        usleep(kDumpLockSleep);
    }
    return locked;
}

bool tryLock(std::mutex& mutex) {
    bool locked = false;
    for (int i = 0; i < kDumpLockRetries; ++i) {
        if (mutex.try_lock()) {
            locked = true;
            break;
        }
        usleep(kDumpLockSleep);
    }
    return locked;
}

using rockchip::rvcam::FourccFormat;

inline uint32_t RvcamFormatToFourCC(rvcam_color_fmt_t fmt) {
    std::map<rvcam_color_fmt_t, FourccFormat> formatMap = {
            {RVCAM_FMT_UYVY_8, FourccFormat::kFormatUYVY},
            {RVCAM_FMT_YUYV_8, FourccFormat::kFormatYUYV},
            {RVCAM_FMT_YVYU_8, FourccFormat::kFormatYVYU},
            {RVCAM_FMT_VYUY_8, FourccFormat::kFormatVYUY},
            {RVCAM_FMT_NV12, FourccFormat::kFormatNV12},
            {RVCAM_FMT_NV21, FourccFormat::kFormatNV21},
            {RVCAM_FMT_NV16, FourccFormat::kFormatNV16},
            {RVCAM_FMT_NV61, FourccFormat::kFormatNV61},
    };

    auto it = std::find_if(std::begin(formatMap), std::end(formatMap),
                           [fmt](const auto& f) { return f.first == fmt; });
    if (it == formatMap.end()) {
        return static_cast<uint32_t>(FourccFormat::kFormatYUYV);
    } else {
        return static_cast<uint32_t>(formatMap[fmt]);
    }
}

inline rvcam_color_fmt_t FourCCToRvcamFormat(uint32_t fmt) {
    std::map<FourccFormat, rvcam_color_fmt_t> formatMap = {
            {FourccFormat::kFormatRGB24, RVCAM_FMT_RGB24},
            {FourccFormat::kFormatUYVY, RVCAM_FMT_UYVY_8},
            {FourccFormat::kFormatYUYV, RVCAM_FMT_YUYV_8},
            {FourccFormat::kFormatYVYU, RVCAM_FMT_YVYU_8},
            {FourccFormat::kFormatVYUY, RVCAM_FMT_VYUY_8},
            {FourccFormat::kFormatNV12, RVCAM_FMT_NV12},
            {FourccFormat::kFormatNV21, RVCAM_FMT_NV21},
            {FourccFormat::kFormatNV16, RVCAM_FMT_NV16},
            {FourccFormat::kFormatNV61, RVCAM_FMT_NV61},
    };
    auto it = std::find_if(std::begin(formatMap), std::end(formatMap), [fmt](const auto& f) {
        return f.first == static_cast<FourccFormat>(fmt);
    });
    if (it == formatMap.end()) {
        return RVCAM_FMT_UYVY_8;
    } else {
        return formatMap[static_cast<FourccFormat>(fmt)];
    }
}

inline rvcam_color_fmt_t PixelFormatToRvcamFormat(PixelFormat fmt) {
    std::map<PixelFormat, rvcam_color_fmt_t> formatMap = {
            {PixelFormat::RGB_888, RVCAM_FMT_RGB24},
            {PixelFormat::YCBCR_422_I, RVCAM_FMT_YUYV_8},
            {PixelFormat::YCBCR_422_SP, RVCAM_FMT_NV16},
            {PixelFormat::YCBCR_420_888, RVCAM_FMT_NV12},
            {PixelFormat::YCRCB_420_SP, RVCAM_FMT_NV21},
            {PixelFormat::YV12, RVCAM_FMT_YVU420},
    };

    auto it = std::find_if(std::begin(formatMap), std::end(formatMap),
                           [fmt](const auto& f) { return f.first == fmt; });
    if (it == formatMap.end()) {
        return RVCAM_FMT_YUYV_8;
    } else {
        return formatMap[fmt];
    }
}

inline float GetBppFromFormat(PixelFormat fmt) {
    float bpp = 0;

    switch (fmt) {
        case PixelFormat::RGB_888:
            bpp = 3.0;
            break;
        case PixelFormat::YCBCR_422_SP:
        case PixelFormat::YCBCR_422_I:
            bpp = 2.0;
            break;
        case PixelFormat::BLOB:
        case PixelFormat::YCBCR_420_888:
        case PixelFormat::YCRCB_420_SP:
        case PixelFormat::YV12:
            bpp = 1.5;
            break;
        default:
            ALOGE("unsupport format 0x%x", fmt);
            return bpp;
    }

    return bpp;
}

inline void CameraAtraceBeginWithParam(const char* format, ...) {
    char* name = NULL;
    va_list args;
    va_start(args, format);
    vasprintf(&name, format, args);
    va_end(args);
    atrace_begin(ATRACE_TAG, name);

    free(name);
    name = NULL;
}
}  // Anonymous namespace

using ::aidl::android::hardware::camera::device::BufferRequestStatus;
using ::aidl::android::hardware::camera::device::CameraBlob;
using ::aidl::android::hardware::camera::device::CameraBlobId;
using ::aidl::android::hardware::camera::device::ErrorMsg;
using ::aidl::android::hardware::camera::device::ShutterMsg;
using ::aidl::android::hardware::camera::device::StreamBuffer;
using ::aidl::android::hardware::camera::device::StreamBufferRet;
using ::aidl::android::hardware::camera::device::StreamBuffersVal;
using ::aidl::android::hardware::camera::device::StreamConfigurationMode;
using ::aidl::android::hardware::camera::device::StreamRotation;
using ::aidl::android::hardware::camera::device::StreamType;
using ::aidl::android::hardware::graphics::common::Dataspace;
using ::android::hardware::camera::common::V1_0::helper::ExifUtils;

// Static instances
const int AutomotiveCameraDeviceSession::kMaxProcessedStream;
const int AutomotiveCameraDeviceSession::kMaxStallStream;
HandleImporter AutomotiveCameraDeviceSession::sHandleImporter;

AutomotiveCameraDeviceSession::AutomotiveCameraDeviceSession(
        const std::shared_ptr<ICameraDeviceCallback>& callback, const ExternalCameraConfig& cfg,
        const std::vector<SupportedV4L2Format>& sortedFormats, const CroppingType& croppingType,
        const common::V1_0::helper::CameraMetadata& chars, const std::string& cameraId,
        rvcam_hndl_t handle) :
      mCallback(callback),
      mCfg(cfg),
      mCameraCharacteristics(chars),
      mSupportedFormats(sortedFormats),
      mCroppingType(croppingType),
      mCameraId(cameraId),
      mMaxThumbResolution(getMaxThumbResolution()),
      mMaxJpegResolution(getMaxJpegResolution()),
      mRvcamContext(handle) {}

Size AutomotiveCameraDeviceSession::getMaxThumbResolution() const {
    return getMaxThumbnailResolution(mCameraCharacteristics);
}

Size AutomotiveCameraDeviceSession::getMaxJpegResolution() const {
    Size ret{0, 0};
    for (auto& fmt : mSupportedFormats) {
        if (fmt.width * fmt.height > ret.width * ret.height) {
            ret = Size{fmt.width, fmt.height};
        }
    }
    return ret;
}

bool AutomotiveCameraDeviceSession::initialize() {
    if (mRvcamContext == nullptr) {
        ALOGE("%s: invalid rvcam device handle !", __FUNCTION__);
        return true;
    }

    initOutputThread();
    if (mOutputThread == nullptr) {
        ALOGE("%s: init OutputThread failed!", __FUNCTION__);
        return true;
    }

    mExifMake = "Generic UVC webcam";
    mExifModel = "Generic UVC webcam";

    mOutputThread->setExifMakeModel(mExifMake, mExifModel);

    status_t status = initDefaultRequests();
    if (status != OK) {
        ALOGE("%s: init default requests failed!", __FUNCTION__);
        return true;
    }

    mRequestMetadataQueue =
            std::make_unique<RequestMetadataQueue>(kMetadataMsgQueueSize, false /* non blocking */);
    if (!mRequestMetadataQueue->isValid()) {
        ALOGE("%s: invalid request fmq", __FUNCTION__);
        return true;
    }

    mResultMetadataQueue =
            std::make_shared<ResultMetadataQueue>(kMetadataMsgQueueSize, false /* non blocking */);
    if (!mResultMetadataQueue->isValid()) {
        ALOGE("%s: invalid result fmq", __FUNCTION__);
        return true;
    }

    mOutputThread->run();
    return false;
}

bool AutomotiveCameraDeviceSession::isInitFailed() {
    Mutex::Autolock _l(mLock);
    if (!mInitialized) {
        mInitFail = initialize();
        mInitialized = true;
    }
    return mInitFail;
}

void AutomotiveCameraDeviceSession::initOutputThread() {
    // Grab a shared_ptr to 'this' from ndk::SharedRefBase::ref()
    std::shared_ptr<AutomotiveCameraDeviceSession> thiz = ref<AutomotiveCameraDeviceSession>();

    if (mCfg.bufferManagerEnabled) {
        mBufferRequestThread = std::make_shared<BufferRequestThread>(/*parent=*/thiz, mCallback);
        mBufferRequestThread->run();
    }

    mOutputThread = std::make_shared<OutputThread>(/*parent=*/thiz, mCroppingType,
                                                   mCameraCharacteristics, mBufferRequestThread);
}

void AutomotiveCameraDeviceSession::closeOutputThread() {
    closeOutputThreadImpl();
}

void AutomotiveCameraDeviceSession::closeOutputThreadImpl() {
    if (mOutputThread != nullptr) {
        mOutputThread->flush();
        mOutputThread->requestExitAndWait();
        mOutputThread.reset();
    }

    if (mCfg.bufferManagerEnabled && mBufferRequestThread != nullptr) {
        mBufferRequestThread->requestExitAndWait();
        mBufferRequestThread.reset();
    }
}

Status AutomotiveCameraDeviceSession::initStatus() const {
    Mutex::Autolock _l(mLock);
    Status status = Status::OK;
    if (mInitFail || mClosed) {
        ALOGI("%s: session initFailed %d closed %d", __FUNCTION__, mInitFail, mClosed);
        status = Status::INTERNAL_ERROR;
    }
    return status;
}

AutomotiveCameraDeviceSession::~AutomotiveCameraDeviceSession() {
    if (!isClosed()) {
        ALOGE("AutomotiveCameraDeviceSession deleted before close!");
        close(/*callerIsDtor*/ true);
    }
}

ScopedAStatus AutomotiveCameraDeviceSession::constructDefaultRequestSettings(
        RequestTemplate in_type, CameraMetadata* _aidl_return) {
    CameraMetadata emptyMetadata;
    Status status = initStatus();
    if (status != Status::OK) {
        return fromStatus(status);
    }
    switch (in_type) {
        case RequestTemplate::PREVIEW:
        case RequestTemplate::STILL_CAPTURE:
        case RequestTemplate::VIDEO_RECORD:
        case RequestTemplate::VIDEO_SNAPSHOT: {
            *_aidl_return = mDefaultRequests[in_type];
            break;
        }
        case RequestTemplate::MANUAL:
        case RequestTemplate::ZERO_SHUTTER_LAG:
            // Don't support MANUAL, ZSL templates
            status = Status::ILLEGAL_ARGUMENT;
            break;
        default:
            ALOGE("%s: unknown request template type %d", __FUNCTION__, static_cast<int>(in_type));
            status = Status::ILLEGAL_ARGUMENT;
            break;
    }
    return fromStatus(status);
}

ScopedAStatus AutomotiveCameraDeviceSession::configureStreams(
        const StreamConfiguration& in_requestedConfiguration,
        std::vector<HalStream>* _aidl_return) {
    uint32_t blobBufferSize = 0;
    _aidl_return->clear();
    Mutex::Autolock _il(mInterfaceLock);

    Status status =
            isStreamCombinationSupported(in_requestedConfiguration, mSupportedFormats, mCfg);
    if (status != Status::OK) {
        return fromStatus(status);
    }

    status = initStatus();
    if (status != Status::OK) {
        return fromStatus(status);
    }

    {
        std::lock_guard<std::mutex> lk(mInflightFramesLock);
        if (!mInflightFrames.empty()) {
            ALOGE("%s: trying to configureStreams while there are still %zu inflight frames!",
                  __FUNCTION__, mInflightFrames.size());
            return fromStatus(Status::INTERNAL_ERROR);
        }
    }

    Mutex::Autolock _l(mLock);
    {
        Mutex::Autolock _cl(mCbsLock);
        // Add new streams
        for (const auto& stream : in_requestedConfiguration.streams) {
            if (mStreamMap.count(stream.id) == 0) {
                mStreamMap[stream.id] = stream;
                mCirculatingBuffers.emplace(stream.id, CirculatingBuffers{});
            }
        }

        // Cleanup removed streams
        for (auto it = mStreamMap.begin(); it != mStreamMap.end();) {
            int id = it->first;
            bool found = false;
            for (const auto& stream : in_requestedConfiguration.streams) {
                if (id == stream.id) {
                    found = true;
                    break;
                }
            }
            if (!found) {
                // Unmap all buffers of deleted stream
                cleanupBuffersLocked(id);
                it = mStreamMap.erase(it);
            } else {
                ++it;
            }
        }
    }

    // Now select a V4L2 format to produce all output streams
    float desiredAr = (mCroppingType == VERTICAL) ? kMaxAspectRatio : kMinAspectRatio;
    uint32_t maxDim = 0;
    for (const auto& stream : in_requestedConfiguration.streams) {
        float aspectRatio = ASPECT_RATIO(stream);
        ALOGI("%s: request stream %dx%d", __FUNCTION__, stream.width, stream.height);
        if ((mCroppingType == VERTICAL && aspectRatio < desiredAr) ||
            (mCroppingType == HORIZONTAL && aspectRatio > desiredAr)) {
            desiredAr = aspectRatio;
        }

        // The dimension that's not cropped
        uint32_t dim = (mCroppingType == VERTICAL) ? stream.width : stream.height;
        if (dim > maxDim) {
            maxDim = dim;
        }
    }

    // Find the smallest format that matches the desired aspect ratio and is wide/high enough
    SupportedV4L2Format v4l2Fmt{.width = 0, .height = 0};
    for (const auto& fmt : mSupportedFormats) {
        uint32_t dim = (mCroppingType == VERTICAL) ? fmt.width : fmt.height;
        if (dim >= maxDim) {
            float aspectRatio = ASPECT_RATIO(fmt);
            if (isAspectRatioClose(aspectRatio, desiredAr)) {
                v4l2Fmt = fmt;
                // since mSupportedFormats is sorted by width then height, the first matching fmt
                // will be the smallest one with matching aspect ratio
                break;
            }
        }
    }

    if (v4l2Fmt.width == 0) {
        // Cannot find exact good aspect ratio candidate, try to find a close one
        for (const auto& fmt : mSupportedFormats) {
            uint32_t dim = (mCroppingType == VERTICAL) ? fmt.width : fmt.height;
            if (dim >= maxDim) {
                float aspectRatio = ASPECT_RATIO(fmt);
                if ((mCroppingType == VERTICAL && aspectRatio < desiredAr) ||
                    (mCroppingType == HORIZONTAL && aspectRatio > desiredAr)) {
                    v4l2Fmt = fmt;
                    break;
                }
            }
        }
    }

    if (v4l2Fmt.width == 0) {
        ALOGE("%s: unable to find a resolution matching (%s at least %d, aspect ratio %f)",
              __FUNCTION__, (mCroppingType == VERTICAL) ? "width" : "height", maxDim, desiredAr);
        return fromStatus(Status::ILLEGAL_ARGUMENT);
    }

    if (configureV4l2StreamLocked(v4l2Fmt) != 0) {
        ALOGE("V4L configuration failed!, format:%c%c%c%c, w %d, h %d", v4l2Fmt.fourcc & 0xFF,
              (v4l2Fmt.fourcc >> 8) & 0xFF, (v4l2Fmt.fourcc >> 16) & 0xFF,
              (v4l2Fmt.fourcc >> 24) & 0xFF, v4l2Fmt.width, v4l2Fmt.height);
        return fromStatus(Status::INTERNAL_ERROR);
    }

    Size v4lSize = {v4l2Fmt.width, v4l2Fmt.height};
    Size thumbSize{0, 0};
    camera_metadata_ro_entry entry =
            mCameraCharacteristics.find(ANDROID_JPEG_AVAILABLE_THUMBNAIL_SIZES);
    for (uint32_t i = 0; i < entry.count; i += 2) {
        Size sz{entry.data.i32[i], entry.data.i32[i + 1]};
        if (sz.width * sz.height > thumbSize.width * thumbSize.height) {
            thumbSize = sz;
        }
    }

    if (thumbSize.width * thumbSize.height == 0) {
        ALOGE("%s: non-zero thumbnail size not available", __FUNCTION__);
        return fromStatus(Status::INTERNAL_ERROR);
    }

    mBlobBufferSize = blobBufferSize;
    auto it = std::find_if(std::begin(in_requestedConfiguration.streams),
                           std::end(in_requestedConfiguration.streams),
                           [](const auto& stream) { return stream.format == PixelFormat::BLOB; });
    if (it != in_requestedConfiguration.streams.end()) {
        Size BlobSize = {it->width, it->height};
        status = mOutputThread->allocateIntermediateBuffers(BlobSize, mMaxThumbResolution,
                                                            in_requestedConfiguration.streams,
                                                            blobBufferSize);
        if (status != Status::OK) {
            ALOGE("%s: allocating intermediate buffers failed!", __FUNCTION__);
            return fromStatus(status);
        }
    }

    std::vector<HalStream>& out = *_aidl_return;
    out.resize(in_requestedConfiguration.streams.size());
    for (size_t i = 0; i < in_requestedConfiguration.streams.size(); i++) {
        out[i].overrideDataSpace = in_requestedConfiguration.streams[i].dataSpace;
        out[i].id = in_requestedConfiguration.streams[i].id;
        // TODO: double check should we add those CAMERA flags
        mStreamMap[in_requestedConfiguration.streams[i].id].usage = out[i].producerUsage =
                static_cast<BufferUsage>(((int64_t)in_requestedConfiguration.streams[i].usage) |
                                         ((int64_t)BufferUsage::CPU_WRITE_OFTEN) |
                                         ((int64_t)BufferUsage::CAMERA_OUTPUT));
        out[i].consumerUsage = static_cast<BufferUsage>(0);
        out[i].maxBuffers = static_cast<int32_t>(mV4L2BufferCount);

        switch (in_requestedConfiguration.streams[i].format) {
            case PixelFormat::BLOB:
            case PixelFormat::YCBCR_420_888:
            case PixelFormat::YCRCB_420_SP:
            case PixelFormat::YV12:  // Used by SurfaceTexture
            case PixelFormat::Y16:
                // No override
                out[i].overrideFormat = in_requestedConfiguration.streams[i].format;
                break;
            case PixelFormat::IMPLEMENTATION_DEFINED:
                // Implementation Defined
                // This should look at the Stream's dataspace flag to determine the format or leave
                // it as is if the rest of the system knows how to handle a private format. To keep
                // this HAL generic, this is being overridden to YUV420
                out[i].overrideFormat = PixelFormat::YCBCR_420_888;
                // Save overridden format in mStreamMap
                mStreamMap[in_requestedConfiguration.streams[i].id].format = out[i].overrideFormat;
                break;
            default:
                ALOGE("%s: unsupported format 0x%x", __FUNCTION__,
                      in_requestedConfiguration.streams[i].format);
                return fromStatus(Status::ILLEGAL_ARGUMENT);
        }
    }

    mFirstRequest = true;
    mLastStreamConfigCounter = in_requestedConfiguration.streamConfigCounter;
    return fromStatus(Status::OK);
}

ScopedAStatus AutomotiveCameraDeviceSession::flush() {
    ATRACE_CALL();
    Mutex::Autolock _il(mInterfaceLock);
    Status status = initStatus();
    if (status != Status::OK) {
        return fromStatus(status);
    }
    mOutputThread->flush();
    return fromStatus(Status::OK);
}

ScopedAStatus AutomotiveCameraDeviceSession::getCaptureRequestMetadataQueue(
        MQDescriptor<int8_t, SynchronizedReadWrite>* _aidl_return) {
    Mutex::Autolock _il(mInterfaceLock);
    *_aidl_return = mRequestMetadataQueue->dupeDesc();
    return fromStatus(Status::OK);
}

ScopedAStatus AutomotiveCameraDeviceSession::getCaptureResultMetadataQueue(
        MQDescriptor<int8_t, SynchronizedReadWrite>* _aidl_return) {
    Mutex::Autolock _il(mInterfaceLock);
    *_aidl_return = mResultMetadataQueue->dupeDesc();
    return fromStatus(Status::OK);
}

ScopedAStatus AutomotiveCameraDeviceSession::isReconfigurationRequired(
        const CameraMetadata& in_oldSessionParams, const CameraMetadata& in_newSessionParams,
        bool* _aidl_return) {
    // reconfiguration required if there is any change in the session params
    *_aidl_return = in_oldSessionParams != in_newSessionParams;
    return fromStatus(Status::OK);
}

int AutomotiveCameraDeviceSession::getScaleCropRegion(HalStreamBuffer& halBuf, ImageRect& inRect,
                                                      ImageRect& outRect) {
    int factor = 100;

    camera_metadata_ro_entry activeArraySize =
            mCameraCharacteristics.find(ANDROID_SENSOR_INFO_ACTIVE_ARRAY_SIZE);
    ALOGV("%s: active region left %d top %d width %d height %d", __FUNCTION__,
          activeArraySize.data.i32[0], activeArraySize.data.i32[1], activeArraySize.data.i32[2],
          activeArraySize.data.i32[3]);

    if (inRect.x < activeArraySize.data.i32[0] || inRect.y < activeArraySize.data.i32[1] ||
        inRect.x + inRect.width > activeArraySize.data.i32[0] + activeArraySize.data.i32[2] ||
        inRect.y + inRect.height > activeArraySize.data.i32[3] + activeArraySize.data.i32[1]) {
        ALOGE("%s: invalid crop region left %d top %d right %d buttom %d", __FUNCTION__, inRect.x,
              inRect.y, inRect.width, inRect.height);
        return -1;
    }

    if (inRect.width * factor / halBuf.width != inRect.height * factor / halBuf.height) {
        // using larger aspect ratio to increase the source crop region first
        int ratio = inRect.width * factor / halBuf.width > inRect.height * factor / halBuf.height
                ? inRect.width * factor / halBuf.width
                : inRect.height * factor / halBuf.height;
        outRect.width = (halBuf.width * ratio / factor) & (~0x01);
        outRect.height = (halBuf.height * ratio / factor) & (~0x01);
        outRect.x = inRect.x - (outRect.width - inRect.width) / 2;
        outRect.y = inRect.y - (outRect.height - inRect.height) / 2;

        if (outRect.x < activeArraySize.data.i32[0] || outRect.y < activeArraySize.data.i32[1]) {
            outRect.x = inRect.x;
            outRect.y = inRect.y;
        }
        // using smaller aspect ratio to decrease the source crop region if out of the active scope
        if (inRect.x + inRect.width > activeArraySize.data.i32[0] + activeArraySize.data.i32[2] ||
            inRect.y + inRect.height > activeArraySize.data.i32[3] + activeArraySize.data.i32[1]) {
            int ratio =
                    inRect.width * factor / halBuf.width < inRect.height * factor / halBuf.height
                    ? inRect.width * factor / halBuf.width
                    : inRect.height * factor / halBuf.height;
            outRect.width = (halBuf.width * ratio / factor) & (~0x01);
            outRect.height = (halBuf.height * ratio / factor) & (~0x01);
            outRect.x = inRect.x + (outRect.width - inRect.width) / 2;
            outRect.y = inRect.y + (outRect.height - inRect.height) / 2;
        }
        ALOGV("%s: resize crop region left %d top %d width %d height %d", __FUNCTION__, outRect.x,
              outRect.y, outRect.width, outRect.height);
    } else {
        outRect = inRect;
    }

    return 0;
}

int AutomotiveCameraDeviceSession::getRotateCropRegion(HalStreamBuffer& halBuf,
                                                       ImageRect& outRect) {
    int factor = 100;

    camera_metadata_ro_entry activeArraySize =
            mCameraCharacteristics.find(ANDROID_SENSOR_INFO_ACTIVE_ARRAY_SIZE);

    // no source crop before transform
    if (outRect.width == 0 || outRect.height == 0) {
        if (activeArraySize.data.i32[2] >= activeArraySize.data.i32[3]) {
            int ratio = activeArraySize.data.i32[3] * factor / activeArraySize.data.i32[2];
            outRect.height = activeArraySize.data.i32[3];
            outRect.width = (activeArraySize.data.i32[3] * ratio / factor) & (~0x01);
            outRect.x = (activeArraySize.data.i32[2] - outRect.width) / 2;
            outRect.y = 0;
        } else {
            int ratio = activeArraySize.data.i32[2] * factor / activeArraySize.data.i32[3];
            outRect.width = activeArraySize.data.i32[2];
            outRect.height = (activeArraySize.data.i32[2] * ratio / factor) & (~0x01);
            outRect.x = 0;
            outRect.y = (activeArraySize.data.i32[3] - outRect.height) / 2;
        }
    } else {
        ImageRect tmpRect{};
        if (outRect.width >= outRect.height) {
            int ratio = outRect.height * factor / outRect.width;
            tmpRect.height = outRect.height;
            tmpRect.width = (outRect.height * ratio / factor) & (~0x01);
            tmpRect.x = outRect.x + (outRect.width - tmpRect.width) / 2;
            tmpRect.y = outRect.y;
        } else {
            int ratio = outRect.width * factor / outRect.height;
            tmpRect.width = outRect.width;
            tmpRect.height = (outRect.width * ratio / factor) & (~0x01);
            tmpRect.x = outRect.x;
            tmpRect.y = outRect.y - (outRect.height - outRect.height) / 2;
        }
        outRect = tmpRect;
    }

    ALOGV("%s: resize crop region left %d top %d width %d height %d", __FUNCTION__, outRect.x,
          outRect.y, outRect.width, outRect.height);

    return 0;
}

int AutomotiveCameraDeviceSession::requestSettingsProcess(
        HalStreamBuffer& halBuf, const common::V1_0::helper::CameraMetadata& settings,
        ImageRect& rect, ImageTransform& rotate) {
    if (settings.exists(ANDROID_SCALER_CROP_REGION)) {
        camera_metadata_ro_entry entry = settings.find(ANDROID_SCALER_CROP_REGION);
        ImageRect requestCrop = {
                .x = entry.data.i32[0],
                .y = entry.data.i32[1],
                .width = entry.data.i32[2],
                .height = entry.data.i32[3],
        };
        ALOGV("%s: request crop region left %d top %d width %d height %d", __FUNCTION__,
              requestCrop.x, requestCrop.y, requestCrop.width, requestCrop.height);

        if (requestCrop.width > halBuf.width || requestCrop.height > halBuf.height) {
            ALOGV("%s: using default crop region left %d top %d width %d height %d", __FUNCTION__,
              requestCrop.x, requestCrop.y, halBuf.width, halBuf.height);
            return 0;
        }

        int ret = getScaleCropRegion(halBuf, requestCrop, rect);
        if (ret) {
            ALOGE("%s : failed to get scale and crop region from request setting", __FUNCTION__);
            return -1;
        }
    }

    if (settings.exists(ANDROID_SCALER_ROTATE_AND_CROP)) {
        camera_metadata_ro_entry entry = settings.find(ANDROID_SCALER_ROTATE_AND_CROP);
        ALOGV("%s : request transform %d", __FUNCTION__, entry.data.i32[0]);

        if (mCfg.halBufferTransferEnabled) {
            int ret = OK;
            rvcam_param_value_t param;

            ret = rvcam_g_param(mRvcamContext, RVCAM_PARAM_COLOR_FMT, &param);
            if (ret != OK) {
                ALOGE("%s: failed to get supported format", __FUNCTION__);
                return -1;
            }

            if (param.color_value == RVCAM_FMT_YUYV_8 &&
                (entry.data.i32[0] == ANDROID_SCALER_ROTATE_AND_CROP_90 ||
                 entry.data.i32[0] == ANDROID_SCALER_ROTATE_AND_CROP_270)) {
                ALOGV("%s: unsupported request ANDROID_SCALER_ROTATE_AND_CROP_90 or "
                      "ANDROID_SCALER_ROTATE_AND_CROP_270",
                      __FUNCTION__);
                return 0;
            }
        } else {
            if (mRvcamFrameFormat == RVCAM_FMT_YUYV_8 &&
                (entry.data.i32[0] == ANDROID_SCALER_ROTATE_AND_CROP_90 ||
                 entry.data.i32[0] == ANDROID_SCALER_ROTATE_AND_CROP_270)) {
                ALOGV("%s: unsupported request ANDROID_SCALER_ROTATE_AND_CROP_90 or "
                      "ANDROID_SCALER_ROTATE_AND_CROP_270",
                      __FUNCTION__);
                return 0;
            }
        }

        if (entry.data.i32[0] == ANDROID_SCALER_ROTATE_AND_CROP_90) {
            rotate = rockchip::rvcam::IMAGE_ROTATE_90;
            int ret = getRotateCropRegion(halBuf, rect);
            if (ret) {
                ALOGE("%s : failed to get rotate and crop region from request setting",
                      __FUNCTION__);
            }
        } else if (entry.data.i32[0] == ANDROID_SCALER_ROTATE_AND_CROP_180) {
            rotate = rockchip::rvcam::IMAGE_ROTATE_180;
        } else if (entry.data.i32[0] == ANDROID_SCALER_ROTATE_AND_CROP_270) {
            rotate = rockchip::rvcam::IMAGE_ROTATE_270;
            int ret = getRotateCropRegion(halBuf, rect);
            if (ret) {
                ALOGE("%s : failed to get rotate and crop region from request setting",
                      __FUNCTION__);
            }
        } else if (entry.data.i32[0] == ANDROID_SCALER_ROTATE_AND_CROP_AUTO) {
            ALOGE("%s : unspported ANDROID_SCALER_ROTATE_AND_CROP_AUTO", __FUNCTION__);
        }
    }

    return 0;
}

int AutomotiveCameraDeviceSession::getReqestSettingsFromAidl(const CaptureRequest& request) {
    const camera_metadata_t* rawSettings = nullptr;
    bool converted;
    CameraMetadata settingsFmq;  // settings from FMQ

    if (request.fmqSettingsSize > 0) {
        // non-blocking read; client must write metadata before calling
        // processOneCaptureRequest
        settingsFmq.metadata.resize(request.fmqSettingsSize);
        bool read =
                mRequestMetadataQueue->read(reinterpret_cast<int8_t*>(settingsFmq.metadata.data()),
                                            request.fmqSettingsSize);
        if (read) {
            converted = convertFromAidl(settingsFmq, &rawSettings);
        } else {
            ALOGE("%s: capture request settings metadata couldn't be read from fmq!", __FUNCTION__);
            converted = false;
        }
    } else {
        converted = convertFromAidl(request.settings, &rawSettings);
    }

    if (converted && rawSettings != nullptr) {
        mLatestReqSetting = rawSettings;
    }

    if (!converted) {
        ALOGE("%s: capture request settings metadata is corrupt!", __FUNCTION__);
        return -1;
    }

    if (mFirstRequest && rawSettings == nullptr) {
        ALOGE("%s: capture request settings must not be null for first request!", __FUNCTION__);
        return -1;
    }

    return 0;
}

bool AutomotiveCameraDeviceSession::internalProcessCaptureRequest(
        const CaptureRequest& request, std::vector<HalStreamBuffer>& halBufs,
        std::vector<buffer_handle_t*>& allBufPtrs, std::vector<int>& allFences,
        std::vector<uint64_t>& allCookies, std::vector<bool>& fenceTimeouts, int& numProcessed) {
    CAMERA_ATRACE_BEGIN_WITH_PARAM("internalProcessCaptureRequest (camera %s, frameNumber %d)",
                                   mCameraId.c_str(), request.frameNumber);
    size_t numOutputBufs = request.outputBuffers.size();
    auto s = importRequestLocked(request, allBufPtrs, allFences);
    if (s != Status::OK) {
        ALOGE("%s : import request failed", __FUNCTION__);
        return false;
    }

    for (size_t j = 0; j < numOutputBufs; j++) {
        HalStreamBuffer halBuf;
        int streamId = halBuf.streamId = request.outputBuffers[j].streamId;
        halBuf.bufferId = request.outputBuffers[j].bufferId;
        const Stream& stream = mStreamMap[streamId];
        halBuf.width = stream.width;
        halBuf.height = stream.height;
        halBuf.format = stream.format;
        halBuf.usage = stream.usage;
        halBuf.bufPtr = allBufPtrs[j];
        halBuf.acquireFence = allFences[j];
        halBuf.fenceTimeout = false;
        halBufs.emplace_back(std::move(halBuf));
    }

    int res = mOutputThread->requestBufferStart(halBufs);
    if (res != 0) {
        ALOGE("%s: send BufferRequest failed! res %d", __FUNCTION__, res);
        return false;
    }

    CAMERA_ATRACE_BEGIN_WITH_PARAM("Wait for BufferRequest done (camera %s, frameNumber %d)",
                                   mCameraId.c_str(), request.frameNumber);
    res = mOutputThread->waitForBufferRequestDone(&halBufs);
    CAMERA_ATRACE_END();

    if (res != 0) {
        ALOGE("%s: wait for BufferRequest done failed! res %d", __FUNCTION__, res);
        return false;
    }

    res = getReqestSettingsFromAidl(request);
    if (res) {
        ALOGE("%s: get raw settings failed!", __FUNCTION__);
        return false;
    }

    rvcam_buffers_t rvcamBuffers{};
    memset(&rvcamBuffers, 0, sizeof(rvcamBuffers));
    rvcamBuffers.is_group = true;
    rvcamBuffers.n_buffers = numOutputBufs;
    rvcamBuffers.buffers = reinterpret_cast<rvcam_buffer_t*>(
            calloc(sizeof(rvcam_buffer_t), rvcamBuffers.n_buffers));
    if (nullptr == rvcamBuffers.buffers) {
        ALOGE("%s : Failed to allocate buffer", __FUNCTION__);
        return false;
    }

    for (size_t j = 0; j < numOutputBufs; j++) {
        auto bufPtr = halBufs[j].bufPtr;
        auto bufferId = halBufs[j].bufferId;
        auto streamId = halBufs[j].streamId;
        const Stream& stream = mStreamMap[streamId];
        bool fenceTimeout = false;
        const int kSyncWaitTimeoutMs = 500;

        if ((*bufPtr) == nullptr) {
            ALOGW("%s: buffer for stream %d missing", __FUNCTION__, streamId);
            fenceTimeout = true;
        } else if (halBufs[j].acquireFence >= 0) {
            int ret = sync_wait(halBufs[j].acquireFence, kSyncWaitTimeoutMs);
            if (ret) {
                fenceTimeout = true;
                fenceTimeouts[j] = true;
            } else {
                fenceTimeouts[j] = false;
                ::close(halBufs[j].acquireFence);
                allFences[j] = -1;
                halBufs[j].acquireFence = -1;
            }
        }
        if (fenceTimeout) {
            ALOGE("%s : Time out waiting fence %d", __FUNCTION__, halBufs[j].acquireFence);
            continue;
            // return false;
        }

        rvcam_color_fmt_t colorFormat;
        uint32_t stride = 0;
        uint32_t size = 0;
        android::base::unique_fd fd;
        buffer_handle_t handle = nullptr;

        if (stream.format == PixelFormat::BLOB) {
            int nv12Fd = -1;
            YCbCrLayout nv12FramLayout;
            auto ret = mOutputThread->getNv12Frame()->getLayout(&nv12FramLayout);
            if (ret != 0) {
                ALOGE("%s : Failed to get NV12 frame layout", __FUNCTION__);
                numProcessed = j;
                return false;
            }
            stride = nv12FramLayout.yStride;
            colorFormat = FourCCToRvcamFormat(mOutputThread->getNv12Frame()->mFourcc);

            nv12Fd = mOutputThread->getNv12Frame()->getFd();
            if (nv12Fd < 0) {
                ALOGE("%s : Failed to get NV12 buffer fd", __FUNCTION__);
                numProcessed = j;
                return false;
            }
            rvcamBuffers.buffers[j].planes[0].fd = nv12Fd;
        } else {
#if ANDROID_VERSION >= 15
            ::android::Rect outRect{0, 0, static_cast<int32_t>(stream.width),
                                  static_cast<int32_t>(stream.height)};
            android_ycbcr outLayout =
                    sHandleImporter.lockYCbCr((*bufPtr), static_cast<uint64_t>(stream.usage),
                                              outRect);
            sHandleImporter.unlock((*bufPtr));
            stride = outLayout.ystride;
#else
            IMapper::Rect outRect{0, 0, static_cast<int32_t>(stream.width),
                                  static_cast<int32_t>(stream.height)};
            YCbCrLayout outLayout =
                    sHandleImporter.lockYCbCr((*bufPtr), static_cast<uint64_t>(stream.usage),
                                              outRect);
            sHandleImporter.unlock((*bufPtr));
            stride = outLayout.yStride;
#endif
            colorFormat = PixelFormatToRvcamFormat(stream.format);
            fd.reset((*bufPtr)->data[0]);
            if (fd < 0 || fcntl(fd, F_GETFD) < 0) {
                ALOGE("%s-%d : Got invalid fd %d", __FUNCTION__, __LINE__, fd.get());
                numProcessed = j;
                (void)fd.release();
                return false;
            }
            rvcamBuffers.buffers[j].planes[0].fd = fd.release();
        }
        size = stride * stream.height * GetBppFromFormat(stream.format);

        /* choose major buffer from multiple stream for each request
         * cookies layout as below :
         * outputBuffers stream id : cookies[48:63]
         * outputBuffers buffer id : cookies[32:47]
         * outputBuffers buffer handle : cookies[0:31] */
        uint64_t cookies = (static_cast<uint64_t>(streamId) << 48) |
                (static_cast<uint64_t>(bufferId) << 32) |
                static_cast<uint64_t>(rvcamBuffers.buffers[j].planes[0].fd);
        allCookies[j] = cookies;

        rvcamBuffers.buffers[j].n_planes = 1;
        rvcamBuffers.buffers[j].color_fmt = colorFormat;
        for (int k = 0; k < RVCAM_MAX_NUM_PLANES; k++) {
            rvcamBuffers.buffers[j].planes[k].width = static_cast<unsigned int>(stream.width);
            rvcamBuffers.buffers[j].planes[k].height = static_cast<unsigned int>(stream.height);
            rvcamBuffers.buffers[j].planes[k].stride = stride;
            rvcamBuffers.buffers[j].planes[k].size = size;
        }
        rvcamBuffers.buffers[j].cookies = cookies;
        if (handle != nullptr) {
            rvcamBuffers.buffers[j].planes[0].p_buf = reinterpret_cast<uintptr_t>(handle);
        }

        ImageRect rect{};
        ImageTransform rotate = rockchip::rvcam::IMAGE_TRANSFORM_NONE;
        res = requestSettingsProcess(halBufs[j], mLatestReqSetting, rect, rotate);
        if (res) {
            ALOGE("%s: get image operation from request setting falied %d", __FUNCTION__, res);
            return false;
        }
        rvcamBuffers.buffers[j].source_crop = {rect.x, rect.y, rect.width, rect.height};
        rvcamBuffers.buffers[j].transform = static_cast<rvcam_transform_t>(rotate);

        CAMERA_ATRACE_BEGIN_WITH_PARAM("set buffer to rvcam (camera %s, frameNumber %d, cookies "
                                       "%" PRIu64 ")",
                                       mCameraId.c_str(), request.frameNumber, cookies);
        ALOGV("%s : camera %s set new rvcam buffer, width = %d, height = %d, format = %d, "
              "stride = %d, size = %d, cookies = %" PRIu64 ", fd = %d",
              __FUNCTION__, mCameraId.c_str(), stream.width, stream.height,
              RvcamFormatToFourCC(colorFormat), stride, size, cookies,
              rvcamBuffers.buffers[j].planes[0].fd);
        CAMERA_ATRACE_END();
    }

    auto ret = rvcam_s_buffers(mRvcamContext, &rvcamBuffers);
    if (OK != ret) {
        ALOGE("%s : rvcam_s_buffers failed with error %d", __FUNCTION__, ret);
        return false;
    }

    free(rvcamBuffers.buffers);
    CAMERA_ATRACE_END();
    return true;
}

ScopedAStatus AutomotiveCameraDeviceSession::processCaptureRequest(
        const std::vector<CaptureRequest>& in_requests,
        const std::vector<BufferCache>& in_cachesToRemove, int32_t* _aidl_return) {
    Mutex::Autolock _il(mInterfaceLock);
    updateBufferCaches(in_cachesToRemove);

    int32_t& numRequestProcessed = *_aidl_return;
    numRequestProcessed = 0;
    Status s = Status::OK;

    std::vector<std::vector<HalStreamBuffer>> halBufs(in_requests.size());
    std::vector<std::vector<buffer_handle_t*>> allBufPtrs(in_requests.size());
    std::vector<std::vector<int>> allFences(in_requests.size());
    std::vector<std::vector<uint64_t>> allCookies(in_requests.size());
    std::vector<std::vector<bool>> allFenceTimeouts(in_requests.size());
    if (mCfg.halBufferTransferEnabled) {
        for (size_t i = 0; i < in_requests.size(); i++) {
            auto numOutputBufs = in_requests[i].outputBuffers.size();
            allCookies[i].resize(numOutputBufs);
            allFences[i].resize(numOutputBufs, -1);
            allBufPtrs[i].resize(numOutputBufs);
            allFenceTimeouts[i].resize(numOutputBufs);
            int numProcessed = 0;
            auto ret = internalProcessCaptureRequest(in_requests[i], halBufs[i], allBufPtrs[i],
                                                     allFences[i], allCookies[i],
                                                     allFenceTimeouts[i], numProcessed);
            if (!ret) {
                for (int j = 0; j < i; j++) {
                    auto numOutputBufs = in_requests[i].outputBuffers.size();
                    for (int k = 0; k < numOutputBufs; k++) {
                        if (allFences[j][k] >= 0) {
                            ::close(allFences[j][k]);
                            allFences[j][k] = -1;
                        }
                    }
                }
                numRequestProcessed = i;
                ALOGE("%s : internalProcessCaptureRequest failed", __FUNCTION__);
                return fromStatus(Status::INTERNAL_ERROR);
            }
        }
    }

    for (size_t i = 0; i < in_requests.size(); i++, numRequestProcessed++) {
        if (mCfg.halBufferTransferEnabled) {
            s = processOneCaptureRequest(in_requests[i], halBufs[i], allBufPtrs[i], allFences[i],
                                         allCookies[i]);
        } else {
            s = processOneCaptureRequest(in_requests[i]);
        }
        if (s != Status::OK) {
            if (mCfg.halBufferTransferEnabled) {
                auto numOutputBufs = in_requests[i].outputBuffers.size();
                for (int k = 0; k < numOutputBufs; k++) {
                    if (allFences[i][k] >= 0) {
                        ::close(allFences[i][k]);
                        allFences[i][k] = -1;
                    }
                }
            }
            break;
        }
    }

    return fromStatus(s);
}

Status AutomotiveCameraDeviceSession::processOneCaptureRequest(const CaptureRequest& request) {
    CAMERA_ATRACE_BEGIN_WITH_PARAM("processOneCaptureRequest (camera %s, frameNumber %d)",
                                   mCameraId.c_str(), request.frameNumber);
    Status status = initStatus();
    if (status != Status::OK) {
        return status;
    }

    if (request.inputBuffer.streamId != -1) {
        ALOGE("%s: automotive camera does not support reprocessing!", __FUNCTION__);
        return Status::ILLEGAL_ARGUMENT;
    }

    Mutex::Autolock _l(mLock);
    if (!mV4l2Streaming) {
        ALOGE("%s: cannot process request in streamOff state!", __FUNCTION__);
        return Status::INTERNAL_ERROR;
    }

    const camera_metadata_t* rawSettings = nullptr;
    bool converted;
    CameraMetadata settingsFmq;  // settings from FMQ

    if (request.fmqSettingsSize > 0) {
        // non-blocking read; client must write metadata before calling
        // processOneCaptureRequest
        settingsFmq.metadata.resize(request.fmqSettingsSize);
        bool read =
                mRequestMetadataQueue->read(reinterpret_cast<int8_t*>(settingsFmq.metadata.data()),
                                            request.fmqSettingsSize);
        if (read) {
            converted = convertFromAidl(settingsFmq, &rawSettings);
        } else {
            ALOGE("%s: capture request settings metadata couldn't be read from fmq!", __FUNCTION__);
            converted = false;
        }
    } else {
        converted = convertFromAidl(request.settings, &rawSettings);
    }

    if (converted && rawSettings != nullptr) {
        mLatestReqSetting = rawSettings;
    }

    if (!converted) {
        ALOGE("%s: capture request settings metadata is corrupt!", __FUNCTION__);
        return Status::ILLEGAL_ARGUMENT;
    }

    if (mFirstRequest && rawSettings == nullptr) {
        ALOGE("%s: capture request settings must not be null for first request!", __FUNCTION__);
        return Status::ILLEGAL_ARGUMENT;
    }

    std::vector<buffer_handle_t*> allBufPtrs;
    std::vector<int> allFences;
    size_t numOutputBufs = request.outputBuffers.size();

    if (numOutputBufs == 0) {
        ALOGE("%s: capture request must have at least one output buffer!", __FUNCTION__);
        return Status::ILLEGAL_ARGUMENT;
    }

    camera_metadata_entry fpsRange = mLatestReqSetting.find(ANDROID_CONTROL_AE_TARGET_FPS_RANGE);
    if (fpsRange.count == 2) {
        double requestFpsMax = fpsRange.data.i32[1];
        double closestFps = 0.0;
        double fpsError = 1000.0;
        bool fpsSupported = false;
        for (const auto& fr : mV4l2StreamingFmt.frameRates) {
            double f = fr.getFramesPerSecond();
            if (std::fabs(requestFpsMax - f) < 1.0) {
                fpsSupported = true;
                break;
            }
            if (std::fabs(requestFpsMax - f) < fpsError) {
                fpsError = std::fabs(requestFpsMax - f);
                closestFps = f;
            }
        }
        if (!fpsSupported) {
            /* This can happen in a few scenarios:
             * 1. The application is sending an FPS range not supported by the configured outputs.
             * 2. The application is sending a valid FPS range for all configured outputs, but
             *    the selected V4L2 size can only run at slower speed. This should be very rare
             *    though: for this to happen a sensor needs to support at least 3 different aspect
             *    ratio outputs, and when (at least) two outputs are both not the main aspect ratio
             *    of the webcam, a third size that's larger might be picked and runs into this
             *    issue.
             */
            ALOGW("%s: cannot reach fps %d! Will do %f instead", __FUNCTION__, fpsRange.data.i32[1],
                  closestFps);
            requestFpsMax = closestFps;
        }

        if (requestFpsMax != mV4l2StreamingFps) {
            {
                std::unique_lock<std::mutex> lk(mV4l2BufferLock);
                while (mNumDequeuedV4l2Buffers != 0) {
                    // Wait until pipeline is idle before reconfigure stream
                    int waitRet = waitForV4L2BufferReturnLocked(lk);
                    if (waitRet != 0) {
                        ALOGE("%s: wait for pipeline idle failed!", __FUNCTION__);
                        return Status::INTERNAL_ERROR;
                    }
                }
            }
            // configureV4l2StreamLocked(mV4l2StreamingFmt, requestFpsMax);
        }
    }

    status = importRequestLocked(request, allBufPtrs, allFences);
    if (status != Status::OK) {
        return status;
    }

    nsecs_t shutterTs = 0;
    std::unique_ptr<V4L2Frame> frameIn = dequeueV4l2FrameLocked(&shutterTs);
    if (frameIn == nullptr) {
        ALOGE("%s: V4L2 deque frame failed!", __FUNCTION__);
        return Status::INTERNAL_ERROR;
    }

    std::shared_ptr<HalRequest> halReq = std::make_shared<HalRequest>();
    halReq->frameNumber = request.frameNumber;
    halReq->setting = mLatestReqSetting;
    halReq->frameIn = std::move(frameIn);
    halReq->shutterTs = shutterTs;
    halReq->buffers.resize(numOutputBufs);
    for (size_t i = 0; i < numOutputBufs; i++) {
        HalStreamBuffer& halBuf = halReq->buffers[i];
        int streamId = halBuf.streamId = request.outputBuffers[i].streamId;
        halBuf.bufferId = request.outputBuffers[i].bufferId;
        const Stream& stream = mStreamMap[streamId];
        halBuf.width = stream.width;
        halBuf.height = stream.height;
        halBuf.format = stream.format;
        halBuf.usage = stream.usage;
        halBuf.bufPtr = allBufPtrs[i];
        halBuf.acquireFence = allFences[i];
        halBuf.fenceTimeout = false;
    }
    {
        std::lock_guard<std::mutex> lk(mInflightFramesLock);
        mInflightFrames.insert(halReq->frameNumber);
    }
    // Send request to OutputThread for the rest of processing
    mOutputThread->submitRequest(halReq);
    mFirstRequest = false;
    CAMERA_ATRACE_END();
    return Status::OK;
}

Status AutomotiveCameraDeviceSession::processOneCaptureRequest(
        const CaptureRequest& request, const std::vector<HalStreamBuffer> halBufs,
        const std::vector<buffer_handle_t*> allBufPtrs, const std::vector<int> allFences,
        const std::vector<uint64_t> allCookies) {
    CAMERA_ATRACE_BEGIN_WITH_PARAM("processOneCaptureRequest (camera %s, frameNumber %d)",
                                   mCameraId.c_str(), request.frameNumber);
    Status status = initStatus();
    if (status != Status::OK) {
        return status;
    }

    if (request.inputBuffer.streamId != -1) {
        ALOGE("%s: automotive camera does not support reprocessing!", __FUNCTION__);
        return Status::ILLEGAL_ARGUMENT;
    }

    Mutex::Autolock _l(mLock);
    if (!mV4l2Streaming) {
        ALOGE("%s: cannot process request in streamOff state!", __FUNCTION__);
        return Status::INTERNAL_ERROR;
    }

    size_t numOutputBufs = request.outputBuffers.size();

    if (numOutputBufs == 0) {
        ALOGE("%s: capture request must have at least one output buffer!", __FUNCTION__);
        return Status::ILLEGAL_ARGUMENT;
    }

    camera_metadata_entry fpsRange = mLatestReqSetting.find(ANDROID_CONTROL_AE_TARGET_FPS_RANGE);
    if (fpsRange.count == 2) {
        double requestFpsMax = fpsRange.data.i32[1];
        double closestFps = 0.0;
        double fpsError = 1000.0;
        bool fpsSupported = false;
        for (const auto& fr : mV4l2StreamingFmt.frameRates) {
            double f = fr.getFramesPerSecond();
            if (std::fabs(requestFpsMax - f) < 1.0) {
                fpsSupported = true;
                break;
            }
            if (std::fabs(requestFpsMax - f) < fpsError) {
                fpsError = std::fabs(requestFpsMax - f);
                closestFps = f;
            }
        }
        if (!fpsSupported) {
            /* This can happen in a few scenarios:
             * 1. The application is sending an FPS range not supported by the configured outputs.
             * 2. The application is sending a valid FPS range for all configured outputs, but
             *    the selected V4L2 size can only run at slower speed. This should be very rare
             *    though: for this to happen a sensor needs to support at least 3 different aspect
             *    ratio outputs, and when (at least) two outputs are both not the main aspect ratio
             *    of the webcam, a third size that's larger might be picked and runs into this
             *    issue.
             */
            ALOGW("%s: cannot reach fps %d! Will do %f instead", __FUNCTION__, fpsRange.data.i32[1],
                  closestFps);
            requestFpsMax = closestFps;
        }

        if (requestFpsMax != mV4l2StreamingFps) {
            {
                std::unique_lock<std::mutex> lk(mV4l2BufferLock);
                while (mNumDequeuedV4l2Buffers != 0) {
                    // Wait until pipeline is idle before reconfigure stream
                    int waitRet = waitForV4L2BufferReturnLocked(lk);
                    if (waitRet != 0) {
                        ALOGE("%s: wait for pipeline idle failed!", __FUNCTION__);
                        return Status::INTERNAL_ERROR;
                    }
                }
            }
            // configureV4l2StreamLocked(mV4l2StreamingFmt, requestFpsMax);
        }
    }

    nsecs_t shutterTs = 0;
    std::vector<int> allReleaseFences(numOutputBufs, -1);
    std::unique_ptr<V4L2Frame> frameIn =
            dequeueV4l2FrameLocked(allCookies, allReleaseFences, &shutterTs);
    if (frameIn == nullptr) {
        ALOGE("%s: V4L2 deque frame failed!", __FUNCTION__);
        return Status::INTERNAL_ERROR;
    }

    std::shared_ptr<HalRequest> halReq = std::make_shared<HalRequest>();
    halReq->frameNumber = request.frameNumber;
    halReq->setting = mLatestReqSetting;
    halReq->frameIn = std::move(frameIn);
    halReq->shutterTs = shutterTs;
    halReq->buffers.resize(numOutputBufs);
    for (size_t i = 0; i < numOutputBufs; i++) {
        HalStreamBuffer& halBuf = halReq->buffers[i];
        halBuf = halBufs[i];
        halBuf.releaseFence = allReleaseFences[i];
    }
    {
        std::lock_guard<std::mutex> lk(mInflightFramesLock);
        mInflightFrames.insert(halReq->frameNumber);
    }
    // Send request to OutputThread for the rest of processing
    mOutputThread->submitRequest(halReq);
    mFirstRequest = false;
    CAMERA_ATRACE_END();
    return Status::OK;
}

ScopedAStatus AutomotiveCameraDeviceSession::signalStreamFlush(
        const std::vector<int32_t>& /*in_streamIds*/, int32_t in_streamConfigCounter) {
    {
        Mutex::Autolock _l(mLock);
        if (in_streamConfigCounter < mLastStreamConfigCounter) {
            // stale call. new streams have been configured since this call was issued.
            // Do nothing.
            return fromStatus(Status::OK);
        }
    }

    // TODO: implement if needed.
    return fromStatus(Status::OK);
}

ScopedAStatus AutomotiveCameraDeviceSession::switchToOffline(
        const std::vector<int32_t>& in_streamsToKeep,
        CameraOfflineSessionInfo* out_offlineSessionInfo,
        std::shared_ptr<ICameraOfflineSession>* _aidl_return) {
    std::vector<NotifyMsg> msgs;
    std::vector<CaptureResult> results;
    CameraOfflineSessionInfo info;
    std::shared_ptr<ICameraOfflineSession> session;
    Status st = switchToOffline(in_streamsToKeep, &msgs, &results, &info, &session);

    mCallback->notify(msgs);
    invokeProcessCaptureResultCallback(results, /* tryWriteFmq= */ true);
    freeReleaseFences(results);

    // setup return values
    *out_offlineSessionInfo = info;
    *_aidl_return = session;
    return fromStatus(st);
}

Status AutomotiveCameraDeviceSession::switchToOffline(
        const std::vector<int32_t>& offlineStreams, std::vector<NotifyMsg>* msgs,
        std::vector<CaptureResult>* results, CameraOfflineSessionInfo* info,
        std::shared_ptr<ICameraOfflineSession>* session) {
    ATRACE_CALL();
    if (offlineStreams.size() > 1) {
        ALOGE("%s: more than one offline stream is not supported", __FUNCTION__);
        return Status::ILLEGAL_ARGUMENT;
    }

    if (msgs == nullptr || results == nullptr || info == nullptr || session == nullptr) {
        ALOGE("%s, output arguments (%p, %p, %p, %p) must not be null", __FUNCTION__, msgs, results,
              info, session);
    }

    Mutex::Autolock _il(mInterfaceLock);
    Status status = initStatus();
    if (status != Status::OK) {
        return status;
    }

    Mutex::Autolock _l(mLock);
    for (auto streamId : offlineStreams) {
        if (!supportOfflineLocked(streamId)) {
            return Status::ILLEGAL_ARGUMENT;
        }
    }

    // pause output thread and get all remaining inflight requests
    auto remainingReqs = mOutputThread->switchToOffline();
    std::vector<std::shared_ptr<HalRequest>> halReqs;

    // Send out buffer/request error for remaining requests and filter requests
    // to be handled in offline mode
    for (auto& halReq : remainingReqs) {
        bool dropReq = canDropRequest(offlineStreams, halReq);
        if (dropReq) {
            // Request is dropped completely. Just send request error and
            // there is no need to send the request to offline session
            processCaptureRequestError(halReq, msgs, results);
            continue;
        }

        // All requests reach here must have at least one offline stream output
        NotifyMsg shutter;
        aidl::android::hardware::camera::device::ShutterMsg shutterMsg =
                {.frameNumber = static_cast<int32_t>(halReq->frameNumber),
                 .timestamp = halReq->shutterTs};
        shutter.set<NotifyMsg::Tag::shutter>(shutterMsg);
        msgs->push_back(shutter);

        std::vector<HalStreamBuffer> offlineBuffers;
        for (const auto& buffer : halReq->buffers) {
            bool dropBuffer = true;
            for (auto offlineStreamId : offlineStreams) {
                if (buffer.streamId == offlineStreamId) {
                    dropBuffer = false;
                    break;
                }
            }
            if (dropBuffer) {
                aidl::android::hardware::camera::device::ErrorMsg errorMsg =
                        {.frameNumber = static_cast<int32_t>(halReq->frameNumber),
                         .errorStreamId = buffer.streamId,
                         .errorCode = ErrorCode::ERROR_BUFFER};

                NotifyMsg error;
                error.set<NotifyMsg::Tag::error>(errorMsg);
                msgs->push_back(error);

                results->push_back({
                        .frameNumber = static_cast<int32_t>(halReq->frameNumber),
                        .outputBuffers = {},
                        .inputBuffer = {.streamId = -1},
                        .partialResult = 0,  // buffer only result
                });

                CaptureResult& result = results->back();
                result.outputBuffers.resize(1);
                StreamBuffer& outputBuffer = result.outputBuffers[0];
                outputBuffer.streamId = buffer.streamId;
                outputBuffer.bufferId = buffer.bufferId;
                outputBuffer.status = BufferStatus::ERROR;
                if (buffer.acquireFence >= 0) {
                    outputBuffer.releaseFence.fds.resize(1);
                    outputBuffer.releaseFence.fds.at(0).set(buffer.acquireFence);
                }
            } else {
                offlineBuffers.push_back(buffer);
            }
        }
        halReq->buffers = offlineBuffers;
        halReqs.push_back(halReq);
    }

    // convert hal requests to offline request
    std::deque<std::shared_ptr<HalRequest>> offlineReqs(halReqs.size());
    size_t i = 0;
    for (auto& v4lReq : halReqs) {
        offlineReqs[i] = std::make_shared<HalRequest>();
        offlineReqs[i]->frameNumber = v4lReq->frameNumber;
        offlineReqs[i]->setting = v4lReq->setting;
        offlineReqs[i]->shutterTs = v4lReq->shutterTs;
        offlineReqs[i]->buffers = v4lReq->buffers;
        std::shared_ptr<V4L2Frame> v4l2Frame(static_cast<V4L2Frame*>(v4lReq->frameIn.get()));
        offlineReqs[i]->frameIn = std::make_shared<AllocatedV4L2Frame>(v4l2Frame);
        i++;
        // enqueue V4L2 frame
        enqueueV4l2Frame(v4l2Frame);
    }

    // Collect buffer caches/streams
    std::vector<Stream> streamInfos(offlineStreams.size());
    std::map<int, CirculatingBuffers> circulatingBuffers;
    {
        Mutex::Autolock _cbsl(mCbsLock);
        for (auto streamId : offlineStreams) {
            circulatingBuffers[streamId] = mCirculatingBuffers.at(streamId);
            mCirculatingBuffers.erase(streamId);
            streamInfos.push_back(mStreamMap.at(streamId));
            mStreamMap.erase(streamId);
        }
    }

    fillOfflineSessionInfo(offlineStreams, offlineReqs, circulatingBuffers, info);
    // create the offline session object
    bool afTrigger;
    {
        std::lock_guard<std::mutex> _lk(mAfTriggerLock);
        afTrigger = mAfTrigger;
    }

    std::shared_ptr<AutomotiveCameraOfflineSession> sessionImpl =
            ndk::SharedRefBase::make<AutomotiveCameraOfflineSession>(mCroppingType,
                                                                     mCameraCharacteristics,
                                                                     mCameraId, mExifMake,
                                                                     mExifModel, mBlobBufferSize,
                                                                     afTrigger, streamInfos,
                                                                     offlineReqs,
                                                                     circulatingBuffers);

    bool initFailed = sessionImpl->initialize();
    if (initFailed) {
        ALOGE("%s: offline session initialize failed!", __FUNCTION__);
        return Status::INTERNAL_ERROR;
    }

    // cleanup stream and buffer caches
    {
        Mutex::Autolock _cbsl(mCbsLock);
        for (auto pair : mStreamMap) {
            cleanupBuffersLocked(/*Stream ID*/ pair.first);
        }
        mCirculatingBuffers.clear();
    }
    mStreamMap.clear();

    // update inflight records
    {
        std::lock_guard<std::mutex> _lk(mInflightFramesLock);
        mInflightFrames.clear();
    }

    // stop v4l2 streaming
    if (v4l2StreamOffLocked() != 0) {
        ALOGE("%s: stop V4L2 streaming failed!", __FUNCTION__);
        return Status::INTERNAL_ERROR;
    }

    // No need to return session if there is no offline requests left
    if (!offlineReqs.empty()) {
        *session = sessionImpl;
    } else {
        *session = nullptr;
    }

    return Status::OK;
}

#define ARRAY_SIZE(a) (sizeof(a) / sizeof(a[0]))
#define UPDATE(md, tag, data, size)               \
    do {                                          \
        if ((md).update((tag), (data), (size))) { \
            ALOGE("Update " #tag " failed!");     \
            return BAD_VALUE;                     \
        }                                         \
    } while (0)

status_t AutomotiveCameraDeviceSession::initDefaultRequests() {
    common::V1_0::helper::CameraMetadata md;

    const uint8_t aberrationMode = ANDROID_COLOR_CORRECTION_ABERRATION_MODE_OFF;
    UPDATE(md, ANDROID_COLOR_CORRECTION_ABERRATION_MODE, &aberrationMode, 1);

    const int32_t exposureCompensation = 0;
    UPDATE(md, ANDROID_CONTROL_AE_EXPOSURE_COMPENSATION, &exposureCompensation, 1);

    const uint8_t videoStabilizationMode = ANDROID_CONTROL_VIDEO_STABILIZATION_MODE_OFF;
    UPDATE(md, ANDROID_CONTROL_VIDEO_STABILIZATION_MODE, &videoStabilizationMode, 1);

    const uint8_t awbMode = ANDROID_CONTROL_AWB_MODE_AUTO;
    UPDATE(md, ANDROID_CONTROL_AWB_MODE, &awbMode, 1);

    const uint8_t aeMode = ANDROID_CONTROL_AE_MODE_ON;
    UPDATE(md, ANDROID_CONTROL_AE_MODE, &aeMode, 1);

    const uint8_t aePrecaptureTrigger = ANDROID_CONTROL_AE_PRECAPTURE_TRIGGER_IDLE;
    UPDATE(md, ANDROID_CONTROL_AE_PRECAPTURE_TRIGGER, &aePrecaptureTrigger, 1);

    const uint8_t afMode = ANDROID_CONTROL_AF_MODE_AUTO;
    UPDATE(md, ANDROID_CONTROL_AF_MODE, &afMode, 1);

    const uint8_t afTrigger = ANDROID_CONTROL_AF_TRIGGER_IDLE;
    UPDATE(md, ANDROID_CONTROL_AF_TRIGGER, &afTrigger, 1);

    const uint8_t sceneMode = ANDROID_CONTROL_SCENE_MODE_DISABLED;
    UPDATE(md, ANDROID_CONTROL_SCENE_MODE, &sceneMode, 1);

    const uint8_t effectMode = ANDROID_CONTROL_EFFECT_MODE_OFF;
    UPDATE(md, ANDROID_CONTROL_EFFECT_MODE, &effectMode, 1);

    const uint8_t flashMode = ANDROID_FLASH_MODE_OFF;
    UPDATE(md, ANDROID_FLASH_MODE, &flashMode, 1);

    const int32_t thumbnailSize[] = {240, 180};
    UPDATE(md, ANDROID_JPEG_THUMBNAIL_SIZE, thumbnailSize, 2);

    const uint8_t jpegQuality = 90;
    UPDATE(md, ANDROID_JPEG_QUALITY, &jpegQuality, 1);
    UPDATE(md, ANDROID_JPEG_THUMBNAIL_QUALITY, &jpegQuality, 1);

    const int32_t jpegOrientation = 0;
    UPDATE(md, ANDROID_JPEG_ORIENTATION, &jpegOrientation, 1);

    const uint8_t oisMode = ANDROID_LENS_OPTICAL_STABILIZATION_MODE_OFF;
    UPDATE(md, ANDROID_LENS_OPTICAL_STABILIZATION_MODE, &oisMode, 1);

    const uint8_t nrMode = ANDROID_NOISE_REDUCTION_MODE_OFF;
    UPDATE(md, ANDROID_NOISE_REDUCTION_MODE, &nrMode, 1);

    const int32_t testPatternModes = ANDROID_SENSOR_TEST_PATTERN_MODE_OFF;
    UPDATE(md, ANDROID_SENSOR_TEST_PATTERN_MODE, &testPatternModes, 1);

    const uint8_t fdMode = ANDROID_STATISTICS_FACE_DETECT_MODE_OFF;
    UPDATE(md, ANDROID_STATISTICS_FACE_DETECT_MODE, &fdMode, 1);

    const uint8_t hotpixelMode = ANDROID_STATISTICS_HOT_PIXEL_MAP_MODE_OFF;
    UPDATE(md, ANDROID_STATISTICS_HOT_PIXEL_MAP_MODE, &hotpixelMode, 1);

    bool support30Fps = false;
    int32_t maxFps = std::numeric_limits<int32_t>::min();
    for (const auto& supportedFormat : mSupportedFormats) {
        for (const auto& fr : supportedFormat.frameRates) {
            int32_t framerateInt = static_cast<int32_t>(fr.getFramesPerSecond());
            if (maxFps < framerateInt) {
                maxFps = framerateInt;
            }
            if (framerateInt == 30) {
                support30Fps = true;
                break;
            }
        }
        if (support30Fps) {
            break;
        }
    }

    int32_t defaultFramerate = support30Fps ? 30 : maxFps;
    int32_t defaultFpsRange[] = {defaultFramerate / 2, defaultFramerate};
    UPDATE(md, ANDROID_CONTROL_AE_TARGET_FPS_RANGE, defaultFpsRange, ARRAY_SIZE(defaultFpsRange));

    uint8_t antibandingMode = ANDROID_CONTROL_AE_ANTIBANDING_MODE_AUTO;
    UPDATE(md, ANDROID_CONTROL_AE_ANTIBANDING_MODE, &antibandingMode, 1);

    const uint8_t controlMode = ANDROID_CONTROL_MODE_AUTO;
    UPDATE(md, ANDROID_CONTROL_MODE, &controlMode, 1);

    for (const auto& type : ndk::enum_range<RequestTemplate>()) {
        common::V1_0::helper::CameraMetadata mdCopy = md;
        uint8_t intent = ANDROID_CONTROL_CAPTURE_INTENT_PREVIEW;
        switch (type) {
            case RequestTemplate::PREVIEW:
                intent = ANDROID_CONTROL_CAPTURE_INTENT_PREVIEW;
                break;
            case RequestTemplate::STILL_CAPTURE:
                intent = ANDROID_CONTROL_CAPTURE_INTENT_STILL_CAPTURE;
                break;
            case RequestTemplate::VIDEO_RECORD:
                intent = ANDROID_CONTROL_CAPTURE_INTENT_VIDEO_RECORD;
                break;
            case RequestTemplate::VIDEO_SNAPSHOT:
                intent = ANDROID_CONTROL_CAPTURE_INTENT_VIDEO_SNAPSHOT;
                break;
            default:
                ALOGV("%s: unsupported RequestTemplate type %d", __FUNCTION__, type);
                continue;
        }
        UPDATE(mdCopy, ANDROID_CONTROL_CAPTURE_INTENT, &intent, 1);
        camera_metadata_t* mdPtr = mdCopy.release();
        uint8_t* rawMd = reinterpret_cast<uint8_t*>(mdPtr);
        CameraMetadata aidlMd;
        aidlMd.metadata.assign(rawMd, rawMd + get_camera_metadata_size(mdPtr));
        mDefaultRequests[type] = aidlMd;
        free_camera_metadata(mdPtr);
    }
    return OK;
}

status_t AutomotiveCameraDeviceSession::fillCaptureResult(common::V1_0::helper::CameraMetadata& md,
                                                          nsecs_t timestamp) {
    bool afTrigger = false;
    {
        std::lock_guard<std::mutex> lk(mAfTriggerLock);
        afTrigger = mAfTrigger;
        if (md.exists(ANDROID_CONTROL_AF_TRIGGER)) {
            camera_metadata_entry entry = md.find(ANDROID_CONTROL_AF_TRIGGER);
            if (entry.data.u8[0] == ANDROID_CONTROL_AF_TRIGGER_START) {
                mAfTrigger = afTrigger = true;
            } else if (entry.data.u8[0] == ANDROID_CONTROL_AF_TRIGGER_CANCEL) {
                mAfTrigger = afTrigger = false;
            }
        }
    }

    // For USB camera, the USB camera handles everything and we don't have control
    // over AF. We only simply fake the AF metadata based on the request
    // received here.
    uint8_t afState;
    if (afTrigger) {
        afState = ANDROID_CONTROL_AF_STATE_FOCUSED_LOCKED;
    } else {
        afState = ANDROID_CONTROL_AF_STATE_INACTIVE;
    }
    UPDATE(md, ANDROID_CONTROL_AF_STATE, &afState, 1);

    camera_metadata_ro_entry activeArraySize =
            mCameraCharacteristics.find(ANDROID_SENSOR_INFO_ACTIVE_ARRAY_SIZE);

    return fillCaptureResultCommon(md, timestamp, activeArraySize);
}

bool AutomotiveCameraDeviceSession::allocRvcamInternalBuffers(uint32_t count) {
    int ret = OK;
    rvcam_param_value_t param;

    ret = rvcam_g_param(mRvcamContext, RVCAM_PARAM_RESOLUTION, &param);
    if (ret != OK) {
        ALOGE("%s: failed to get supported resolution", __FUNCTION__);
        return false;
    } else {
        mRvcamFrameWidth = param.res_value.width;
        mRvcamFrameHeight = param.res_value.height;
    }

    FrameBufferInfo info = {
            .owner = FrameBufferOwner::kGralloc,
            .width = mRvcamFrameWidth,
            .height = mRvcamFrameHeight,
            .format = RvcamFormatToFourCC(mRvcamFrameFormat),
            .flags = (uint64_t)FrameBufferUsage::kHwCameraWrite |
                    (uint64_t)FrameBufferUsage::kSwWriteOften |
                    (uint64_t)FrameBufferUsage::kSwReadOften |
                    (uint64_t)FrameBufferUsage::kPrivate3,
    };

    mGraphBuffers.clear();

    for (int i = 0; i < count; i++) {
        FrameBuffer* b = nullptr;
        auto ret = mGraphAllocator.Allocate(info, &b);
        if (ret != OK || b == nullptr) {
            ALOGI("Failed to allocate buffer, retrying without kPrivate3 flag");
            info.flags &= ~(uint64_t)FrameBufferUsage::kPrivate3;
            ret = mGraphAllocator.Allocate(info, &b);
            if (ret != OK || b == nullptr) {
                ALOGE("Failed to allocate buffer again");
                mGraphBuffers.clear();
                return false;
            }
        }
        mGraphBuffers.push_back(std::move(std::unique_ptr<FrameBuffer>(b)));
    }

    if (mRvcamBuffers.buffers) {
        free(mRvcamBuffers.buffers);
        mRvcamBuffers.buffers = NULL;
    }

    memset(&mRvcamBuffers, 0, sizeof(mRvcamBuffers));
    mRvcamBuffers.color_fmt = mRvcamFrameFormat;
    mRvcamBuffers.is_group = false;
    mRvcamBuffers.n_buffers = count;
    mRvcamBuffers.buffers =
            reinterpret_cast<rvcam_buffer_t*>(calloc(sizeof(rvcam_buffer_t), count));
    if (nullptr == mRvcamBuffers.buffers) {
        ALOGE("Failed to allocate buffer");
        mGraphBuffers.clear();
        return false;
    }

    for (int i = 0; i < count; i++) {
        mRvcamBuffers.buffers[i].n_planes = 1;
        for (int j = 0; j < RVCAM_MAX_NUM_PLANES; j++) {
            mRvcamBuffers.buffers[i].planes[j] = {mGraphBuffers[i].get()->width(),
                                                  mGraphBuffers[i].get()->height(),
                                                  mGraphBuffers[i].get()->stride(),
                                                  mGraphBuffers[i].get()->size(),
                                                  0,
                                                  -1};
        }
        uint64_t cookies = (uint64_t)mGraphBuffers[i].get();
        mRvcamBuffers.buffers[i].cookies = cookies;
        mRvcamBuffers.buffers[i].planes[0].fd =
                reinterpret_cast<GrallocFrameBuffer*>(mGraphBuffers[i].get())->plane()->fd.Get();
    }
    return true;
}

int AutomotiveCameraDeviceSession::configureV4l2StreamLocked(const SupportedV4L2Format& v4l2Fmt,
                                                             double requestFps) {
    ATRACE_CALL();
    int ret = v4l2StreamOffLocked();
    if (ret != OK) {
        ALOGE("%s: stop v4l2 streaming failed: ret %d", __FUNCTION__, ret);
        return ret;
    }

    // VIDIOC_S_FMT w/h/fmt
    v4l2_format fmt;
    fmt.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    fmt.fmt.pix.width = v4l2Fmt.width;
    fmt.fmt.pix.height = v4l2Fmt.height;
    fmt.fmt.pix.pixelformat = v4l2Fmt.fourcc;
    fmt.fmt.pix.sizeimage = fmt.fmt.pix.width * fmt.fmt.pix.height * kMaxBytesPerPixel;

    if (v4l2Fmt.width != fmt.fmt.pix.width || v4l2Fmt.height != fmt.fmt.pix.height ||
        v4l2Fmt.fourcc != fmt.fmt.pix.pixelformat) {
        ALOGE("%s: S_FMT expect %c%c%c%c %dx%d, got %c%c%c%c %dx%d instead!", __FUNCTION__,
              v4l2Fmt.fourcc & 0xFF, (v4l2Fmt.fourcc >> 8) & 0xFF, (v4l2Fmt.fourcc >> 16) & 0xFF,
              (v4l2Fmt.fourcc >> 24) & 0xFF, v4l2Fmt.width, v4l2Fmt.height,
              fmt.fmt.pix.pixelformat & 0xFF, (fmt.fmt.pix.pixelformat >> 8) & 0xFF,
              (fmt.fmt.pix.pixelformat >> 16) & 0xFF, (fmt.fmt.pix.pixelformat >> 24) & 0xFF,
              fmt.fmt.pix.width, fmt.fmt.pix.height);
        return -EINVAL;
    }

    uint32_t bufferSize = fmt.fmt.pix.sizeimage;
    ALOGI("%s: V4L2 buffer size is %d", __FUNCTION__, bufferSize);
    uint32_t expectedMaxBufferSize = kMaxBytesPerPixel * fmt.fmt.pix.width * fmt.fmt.pix.height;
    if ((bufferSize == 0) || (bufferSize > expectedMaxBufferSize)) {
        ALOGE("%s: V4L2 buffer size: %u looks invalid. Expected maximum size: %u", __FUNCTION__,
              bufferSize, expectedMaxBufferSize);
        return -EINVAL;
    }
    mMaxV4L2BufferSize = bufferSize;

    rvcam_param_value_t param;
    ret = rvcam_g_param(mRvcamContext, RVCAM_PARAM_RESOLUTION, &param);
    if (ret != OK) {
        ALOGE("%s: failed to get supported format", __FUNCTION__);
        return false;
    }

    const double kDefaultFps = 30.0;
    double fps = std::numeric_limits<double>::max();
    if (requestFps != 0.0) {
        fps = requestFps;
    } else {
        double maxFps = -1.0;
        // Try to pick the slowest fps that is at least 30
        double f = param.res_value.fps;
        if (maxFps < f) {
            maxFps = f;
        }
        if (f >= kDefaultFps && f < fps) {
            fps = f;
        }
        // No fps > 30 found, use the highest fps available within supported formats.
        if (fps == std::numeric_limits<double>::max()) {
            fps = maxFps;
        }
    }

    int fpsRet = setV4l2FpsLocked(fps);
    if (fpsRet != 0 && fpsRet != -EINVAL) {
        ALOGE("%s: set fps failed: %s", __FUNCTION__, strerror(fpsRet));
        return fpsRet;
    }

    uint32_t v4lBufferCount = (fps >= kDefaultFps) ? mCfg.numVideoBuffers : mCfg.numStillBuffers;
    mV4L2BufferCount = v4lBufferCount;

    if (!mCfg.halBufferTransferEnabled) {
        // VIDIOC_REQBUFS: create buffers
        // VIDIOC_QUERYBUF:  get buffer offset in the V4L2 fd
        // VIDIOC_QBUF: send buffer to driver
        if (!mAllocRvcamInternalBuffers) {
            if (!allocRvcamInternalBuffers(v4lBufferCount)) {
                ALOGE("%s: allocRvcamInternalBuffers failed", __FUNCTION__);
                return -1;
            }

            rvcam_param_value_t param_value;
            param_value.buf_mode = RVCAM_BUFFER_MODE_EXTERNAL;
            ret = rvcam_s_param(mRvcamContext, RVCAM_PARAM_BUFFER_MODE, &param_value);
            if (ret != OK) {
                ALOGE("%s : rvcam_s_param buffer mode failed", __FUNCTION__);
                return ret;
            }
            mAllocRvcamInternalBuffers = true;
        }

        ret = rvcam_s_buffers(mRvcamContext, &mRvcamBuffers);
        if (OK != ret) {
            ALOGE("rvcam_s_buffers failed with error %d", ret);
            return -1;
        }
    } else {
        if (!mAllocRvcamInternalBuffers) {
            rvcam_param_value_t param_value;
            param_value.buf_mode = RVCAM_BUFFER_MODE_TRANSPARENT;
            ret = rvcam_s_param(mRvcamContext, RVCAM_PARAM_BUFFER_MODE, &param_value);
            if (ret != OK) {
                ALOGE("%s : rvcam_s_param buffer mode failed", __FUNCTION__);
                return ret;
            }
            mAllocRvcamInternalBuffers = true;
        }
    }

#if 0
    rvcam_param_value_t param_value;
    rvcam_stream_event_cb_info_t info;
    info.cb = static_cast<rvcam_stream_event_cb_t>(detail::rvcamEventCallback);
    info.ctx = static_cast<rvcam_hndl_t>(this);
    param_value.ptr_value = reinterpret_cast<void*>(&info);
    ret = rvcam_s_param(mRvcamContext, RVCAM_PARAM_EVENT_CB, &param_value);
    if (ret != OK) {
        ALOGE("rvcam_s_param failed");
        return -1;
    }
#endif

    // VIDIOC_STREAMON: start streaming
    ret = rvcam_start(mRvcamContext);
    if (ret != OK) {
        ALOGE("rvcam_start failed");
        return -1;
    }

    ALOGI("%s: start V4L2 streaming %dx%d@%ffps", __FUNCTION__, v4l2Fmt.width, v4l2Fmt.height, fps);
    mV4l2StreamingFmt = v4l2Fmt;
    mV4l2Streaming = true;
    return OK;
}

std::unique_ptr<V4L2Frame> AutomotiveCameraDeviceSession::dequeueV4l2FrameLocked(
        nsecs_t* shutterTs) {
    CAMERA_ATRACE_BEGIN_WITH_PARAM("dequeueV4l2FrameLocked (camera %s)", mCameraId.c_str());
    std::unique_ptr<V4L2Frame> ret = nullptr;
    if (shutterTs == nullptr) {
        ALOGE("%s: shutterTs must not be null!", __FUNCTION__);
        return ret;
    }

    {
        std::unique_lock<std::mutex> lk(mV4l2BufferLock);
        if (mNumDequeuedV4l2Buffers == mV4L2BufferCount) {
            int waitRet = waitForV4L2BufferReturnLocked(lk);
            if (waitRet != 0) {
                return ret;
            }
        }
    }

    ATRACE_BEGIN("VIDIOC_DQBUF");
    rvcam_frame_info_t info{};
    int get_ret = 0;
    uint64_t timeout = 300;
    get_ret = rvcam_get_frame(this->mRvcamContext, &info, timeout, 0);
    if (get_ret != OK || info.idx == 0) {
        ALOGE("%s: RVCAM wait buf ready timeout!", __FUNCTION__);
        ATRACE_END();
        return ret;
    }

    ALOGV("%s: RVCAM get frame %" PRIu64 "!", __FUNCTION__, info.idx);
    ATRACE_END();

    if (info.timestamp != preTimestamp) {
        *shutterTs = info.timestamp;
    } else {
        *shutterTs = systemTime(SYSTEM_TIME_MONOTONIC);
        ALOGW("%s: V4L2 timestamp %llu is not increasing! using system timestamp %llu", __FUNCTION__,
              info.timestamp, *shutterTs);
    }
    preTimestamp = info.timestamp;

    nsecs_t currentTime = 0;
    if (*shutterTs > (currentTime = systemTime(SYSTEM_TIME_MONOTONIC))) {
        *shutterTs = systemTime(SYSTEM_TIME_MONOTONIC);
        ALOGW("%s: V4L2 timestamp %llu is ahead of current timestamp! using current timestamp %llu", __FUNCTION__,
              info.timestamp, *shutterTs);
    }

    {
        std::lock_guard<std::mutex> lk(mV4l2BufferLock);
        mNumDequeuedV4l2Buffers++;
    }

    int graphBufferFd = -1;
    uint32_t stride = 0;
    uint32_t size = 0;
    std::shared_ptr<GrallocFrameBuffer> graphBuffersPtr = nullptr;
    auto it = std::find_if(mGraphBuffers.begin(), mGraphBuffers.end(),
                           [&](const auto& b) -> bool { return (uint64_t)b.get() == info.idx; });
    if (it != mGraphBuffers.end()) {
        graphBufferFd = reinterpret_cast<GrallocFrameBuffer*>(it->get())->plane()->fd.Get();
        stride = it->get()->stride();
        size = it->get()->size();
    } else {
        ALOGE("%s: invalid rvcam buffer index %" PRIu64 "!", __FUNCTION__, info.idx);
        return ret;
    }

    CAMERA_ATRACE_END();
    v4l2_buffer buffer{};
    return std::make_unique<V4L2Frame>(mV4l2StreamingFmt.width, mV4l2StreamingFmt.height, stride,
                                       mV4l2StreamingFmt.fourcc, info.idx, graphBufferFd, size,
                                       buffer.m.offset);
}

std::unique_ptr<V4L2Frame> AutomotiveCameraDeviceSession::dequeueV4l2FrameLocked(
        const std::vector<uint64_t> allCookies,
        /*out*/ std::vector<int>& allReleaseFences, /*out*/ nsecs_t* shutterTs) {
    CAMERA_ATRACE_BEGIN_WITH_PARAM("dequeueV4l2FrameLocked (camera %s)", mCameraId.c_str());
    std::unique_ptr<V4L2Frame> ret = nullptr;
    if (shutterTs == nullptr) {
        ALOGE("%s: shutterTs must not be null!", __FUNCTION__);
        return ret;
    }

    if (!mV4l2Streaming) return ret;

    int i = 0;
    rvcam_frame_info_t info{};
    while (i < allCookies.size()) {
        uint64_t timeout = 300;
        auto get_ret = rvcam_get_frame(this->mRvcamContext, &info, timeout, 0);
        if (get_ret != OK) {
            ALOGE("%s: camera %s RVCAM get frame failed!", __FUNCTION__, mCameraId.c_str());
            for (int k = 0; k < allCookies.size(); k++) {
                if (allReleaseFences[k] >= 0) {
                    ::close(allReleaseFences[k]);
                    allReleaseFences[k] = -1;
                }
            }
            return ret;
        }

        int j = 0;
        for (j = 0; j < allCookies.size(); j++) {
            if (info.idx == allCookies[j]) {
                break;
            }
        }
        if (j == allCookies.size()) {
            ALOGE("%s: camera %s RVCAM wait buf cookies %llu wrong!", __FUNCTION__,
                  mCameraId.c_str(), info.idx);
            for (int k = 0; k < allCookies.size(); k++) {
                if (allReleaseFences[k] >= 0) {
                    ::close(allReleaseFences[k]);
                    allReleaseFences[k] = -1;
                }
            }
            return ret;
        }

        allReleaseFences[j] = info.release_fence;
        ALOGV("%s: camera %s RVCAM get frame %" PRIu64 ", release fence %d !", __FUNCTION__,
              mCameraId.c_str(), info.idx, info.release_fence);
        i++;
    }

    if (info.timestamp != preTimestamp) {
        *shutterTs = info.timestamp;
    } else {
        *shutterTs = systemTime(SYSTEM_TIME_MONOTONIC);
        ALOGW("%s: V4L2 timestamp %llu is not increasing! using system timestamp %llu", __FUNCTION__,
              info.timestamp, *shutterTs);
    }
    preTimestamp = info.timestamp;

    nsecs_t currentTime = 0;
    if (*shutterTs > (currentTime = systemTime(SYSTEM_TIME_MONOTONIC))) {
        *shutterTs = systemTime(SYSTEM_TIME_MONOTONIC);
        ALOGW("%s: V4L2 timestamp %llu is ahead of current timestamp! using current timestamp %llu", __FUNCTION__,
              info.timestamp, *shutterTs);
    }

    CAMERA_ATRACE_END();
    v4l2_buffer buffer{};
    return std::make_unique<V4L2Frame>(mV4l2StreamingFmt.width, mV4l2StreamingFmt.height, -1,
                                       mV4l2StreamingFmt.fourcc, -1, -1, buffer.bytesused,
                                       buffer.m.offset);
}

void AutomotiveCameraDeviceSession::enqueueV4l2Frame(const std::shared_ptr<V4L2Frame>& frame) {
    ATRACE_CALL();
    frame->unmap();
    CAMERA_ATRACE_BEGIN_WITH_PARAM("release frame to rvcam (camera %s, cookies %" PRIu64 ")",
                                   mCameraId.c_str(), frame->mBufferIndex);
    auto ret = rvcam_release_frame(this->mRvcamContext, frame->mBufferIndex);
    if (ret != OK) {
        ALOGE("%s: RVCAM release frame failed!", __FUNCTION__);
        return;
    }
    ALOGV("%s: RVCAM release frame %" PRIu64 "!", __FUNCTION__, frame->mBufferIndex);
    CAMERA_ATRACE_END();

    {
        std::lock_guard<std::mutex> lk(mV4l2BufferLock);
        mNumDequeuedV4l2Buffers--;
    }
    mV4L2BufferReturned.notify_one();
}

bool AutomotiveCameraDeviceSession::isSupported(
        const Stream& stream, const std::vector<SupportedV4L2Format>& supportedFormats,
        const ExternalCameraConfig& devCfg) {
    Dataspace ds = stream.dataSpace;
    PixelFormat fmt = stream.format;
    uint32_t width = stream.width;
    uint32_t height = stream.height;
    // TODO: check usage flags

    if (stream.streamType != StreamType::OUTPUT) {
        ALOGE("%s: does not support non-output stream type", __FUNCTION__);
        return false;
    }

    if (stream.rotation != StreamRotation::ROTATION_0) {
        ALOGE("%s: does not support stream rotation", __FUNCTION__);
        return false;
    }

    switch (fmt) {
        case PixelFormat::BLOB:
            if (ds != Dataspace::JFIF) {
                ALOGI("%s: BLOB format does not support dataSpace %x", __FUNCTION__, ds);
                return false;
            }
            break;
        case PixelFormat::IMPLEMENTATION_DEFINED:
        case PixelFormat::YCBCR_420_888:
        case PixelFormat::YCRCB_420_SP:
        case PixelFormat::YV12:
            // TODO: check what dataspace we can support here.
            // intentional no-ops.
            break;
        case PixelFormat::Y16:
            if (!devCfg.depthEnabled) {
                ALOGI("%s: Depth is not Enabled", __FUNCTION__);
                return false;
            }
            if (!(static_cast<int32_t>(ds) & static_cast<int32_t>(Dataspace::DEPTH))) {
                ALOGI("%s: Y16 supports only dataSpace DEPTH", __FUNCTION__);
                return false;
            }
            break;
        default:
            ALOGI("%s: does not support format %x", __FUNCTION__, fmt);
            return false;
    }

    // Assume we can convert any V4L2 format to any of supported output format for now, i.e.
    // ignoring v4l2Fmt.fourcc for now. Might need more subtle check if we support more v4l format
    // in the futrue.
    for (const auto& v4l2Fmt : supportedFormats) {
        if (width == v4l2Fmt.width && height == v4l2Fmt.height) {
            return true;
        }
    }
    ALOGI("%s: resolution %dx%d is not supported", __FUNCTION__, width, height);
    return false;
}

Status AutomotiveCameraDeviceSession::importRequestLocked(const CaptureRequest& request,
                                                          std::vector<buffer_handle_t*>& allBufPtrs,
                                                          std::vector<int>& allFences) {
    if (mCfg.bufferManagerEnabled) {
        return importRequestLockedImpl(request, allBufPtrs, allFences, /*allowEmptyBuf*/ true);
    }
    return importRequestLockedImpl(request, allBufPtrs, allFences, /*allowEmptyBuf*/ false);
}

Status AutomotiveCameraDeviceSession::importRequestLockedImpl(
        const CaptureRequest& request, std::vector<buffer_handle_t*>& allBufPtrs,
        std::vector<int>& allFences, bool allowEmptyBuf) {
    size_t numOutputBufs = request.outputBuffers.size();
    size_t numBufs = numOutputBufs;
    // Validate all I/O buffers
    std::vector<buffer_handle_t> allBufs;
    std::vector<uint64_t> allBufIds;
    allBufs.resize(numBufs);
    allBufIds.resize(numBufs);
    allBufPtrs.resize(numBufs);
    allFences.resize(numBufs, -1);
    std::vector<int32_t> streamIds(numBufs);

    for (size_t i = 0; i < numOutputBufs; i++) {
        allBufs[i] = ::android::makeFromAidl(request.outputBuffers[i].buffer);
        allBufIds[i] = request.outputBuffers[i].bufferId;
        allBufPtrs[i] = &allBufs[i];
        streamIds[i] = request.outputBuffers[i].streamId;
        allFences[i] = -1;
    }

    {
        Mutex::Autolock _l(mCbsLock);
        for (size_t i = 0; i < numBufs; i++) {
            Status st = importBufferLocked(streamIds[i], allBufIds[i], allBufs[i], &allBufPtrs[i], allowEmptyBuf);
            if (st != Status::OK) {
                // Detailed error logs printed in importBuffer
                return st;
            }
            native_handle_t* handle = (native_handle_t*)(allBufs[i]);
            native_handle_delete(handle);
        }
    }

    // All buffers are imported. Now validate output buffer acquire fences
    for (size_t i = 0; i < numOutputBufs; i++) {
        auto acquireFence = ::android::makeFromAidl(request.outputBuffers[i].acquireFence);
        if (!sHandleImporter.importFence(acquireFence, allFences[i])) {
            ALOGE("%s: output buffer %zu acquire fence is invalid", __FUNCTION__, i);
            cleanupInflightFences(allFences, i);
            native_handle_delete(acquireFence);
            return Status::INTERNAL_ERROR;
        } else {
            native_handle_delete(acquireFence);
        }
    }
    return Status::OK;
}

Status AutomotiveCameraDeviceSession::importBuffer(int32_t streamId, uint64_t bufId,
                                                   buffer_handle_t buf,
                                                   /*out*/ buffer_handle_t** outBufPtr) {
    Mutex::Autolock _l(mCbsLock);
    return importBufferLocked(streamId, bufId, buf, outBufPtr, false);
}

Status AutomotiveCameraDeviceSession::importBufferLocked(int32_t streamId, uint64_t bufId,
                                                         buffer_handle_t buf,
                                                         buffer_handle_t** outBufPtr, bool allowEmptyBuf) {
    return importBufferImpl(mCirculatingBuffers, sHandleImporter, streamId, bufId, buf, outBufPtr, allowEmptyBuf);

}

ScopedAStatus AutomotiveCameraDeviceSession::close() {
    close(false);
    return fromStatus(Status::OK);
}

void AutomotiveCameraDeviceSession::close(bool callerIsDtor) {
    Mutex::Autolock _il(mInterfaceLock);
    bool closed = isClosed();
    if (!closed) {
        if (callerIsDtor) {
            closeOutputThreadImpl();
        } else {
            closeOutputThread();
        }

        Mutex::Autolock _l(mLock);
        // free all buffers
        {
            Mutex::Autolock _cbsl(mCbsLock);
            for (auto pair : mStreamMap) {
                cleanupBuffersLocked(/*Stream ID*/ pair.first);
            }
        }
        v4l2StreamOffLocked();
        ALOGV("%s: closing camera CTX %p", __FUNCTION__, mRvcamContext);
        auto ret = rvcam_close(mRvcamContext);
        if (ret != OK) {
            ALOGE("%s: rvcam_close() failed", __FUNCTION__);
        }
        mRvcamContext = nullptr;
        mClosed = true;
    }
}

void AutomotiveCameraDeviceSession::closeUnlocked(bool callerIsDtor) {
    bool closed = isClosed();
    if (!closed) {
        if (callerIsDtor) {
            closeOutputThreadImpl();
        } else {
            closeOutputThread();
        }

        Mutex::Autolock _l(mLock);
        // free all buffers
        {
            Mutex::Autolock _cbsl(mCbsLock);
            for (auto pair : mStreamMap) {
                cleanupBuffersLocked(/*Stream ID*/ pair.first);
            }
        }
        v4l2StreamOffLocked();
        ALOGV("%s: closing camera CTX %p", __FUNCTION__, mRvcamContext);
        auto ret = rvcam_close(mRvcamContext);
        if (ret != OK) {
            ALOGE("%s: rvcam_close() failed", __FUNCTION__);
        }
        mRvcamContext = nullptr;
        mClosed = true;
    }
}

bool AutomotiveCameraDeviceSession::isClosed() {
    Mutex::Autolock _l(mLock);
    return mClosed;
}

ScopedAStatus AutomotiveCameraDeviceSession::repeatingRequestEnd(
        int32_t /*in_frameNumber*/, const std::vector<int32_t>& /*in_streamIds*/) {
    // TODO: Figure this one out.
    return fromStatus(Status::OK);
}

int AutomotiveCameraDeviceSession::v4l2StreamOffLocked() {
    if (!mV4l2Streaming) {
        return OK;
    }

    {
        std::lock_guard<std::mutex> lk(mV4l2BufferLock);
        if (mNumDequeuedV4l2Buffers != 0) {
            ALOGE("%s: there are %zu inflight V4L buffers", __FUNCTION__, mNumDequeuedV4l2Buffers);
            return -1;
        }
    }
    mV4L2BufferCount = 0;

    // VIDIOC_STREAMOFF
    int ret = rvcam_stop(mRvcamContext);
    if (ret != OK) {
        ALOGE("%s: rvcam_stop failed", __FUNCTION__);
        return -1;
    }

    {
        std::lock_guard<std::mutex> lk(mRvcamBufferLock);
        mRvcamBufferIndexes.clear();
    }

    mV4l2Streaming = false;
    return OK;
}

int AutomotiveCameraDeviceSession::setV4l2FpsLocked(double fps) {
    // VIDIOC_G_PARM/VIDIOC_S_PARM: set fps
    v4l2_streamparm streamparm = {.type = V4L2_BUF_TYPE_VIDEO_CAPTURE};

    // fps is float, approximate by a fraction.
    const int kFrameRatePrecision = 10000;
    streamparm.parm.capture.timeperframe.numerator = kFrameRatePrecision;
    streamparm.parm.capture.timeperframe.denominator = (fps * kFrameRatePrecision);

    // TODO(RVCAM): s_param

    double retFps = streamparm.parm.capture.timeperframe.denominator /
            static_cast<double>(streamparm.parm.capture.timeperframe.numerator);
    if (std::fabs(fps - retFps) > 1.0) {
        ALOGE("%s: expect fps %f, got %f instead", __FUNCTION__, fps, retFps);
        return -1;
    }
    mV4l2StreamingFps = fps;
    return 0;
}

void AutomotiveCameraDeviceSession::cleanupInflightFences(std::vector<int>& allFences,
                                                          size_t numFences) {
    for (size_t j = 0; j < numFences; j++) {
        sHandleImporter.closeFence(allFences[j]);
        allFences[j] = -1;
    }
}

void AutomotiveCameraDeviceSession::cleanupBuffersLocked(int id) {
    for (auto& pair : mCirculatingBuffers.at(id)) {
        sHandleImporter.freeBuffer(pair.second);
    }
    mCirculatingBuffers[id].clear();
    mCirculatingBuffers.erase(id);
}

void AutomotiveCameraDeviceSession::notifyShutter(int32_t frameNumber, nsecs_t shutterTs) {
    NotifyMsg msg;
    msg.set<NotifyMsg::Tag::shutter>(ShutterMsg{
            .frameNumber = frameNumber,
            .timestamp = shutterTs,
    });
    mCallback->notify({msg});
}
void AutomotiveCameraDeviceSession::notifyError(int32_t frameNumber, int32_t streamId,
                                                ErrorCode ec) {
    NotifyMsg msg;
    msg.set<NotifyMsg::Tag::error>(ErrorMsg{
            .frameNumber = frameNumber,
            .errorStreamId = streamId,
            .errorCode = ec,
    });
    mCallback->notify({msg});
}

void AutomotiveCameraDeviceSession::invokeProcessCaptureResultCallback(
        std::vector<CaptureResult>& results, bool tryWriteFmq) {
    if (mProcessCaptureResultLock.tryLock() != OK) {
        const nsecs_t NS_TO_SECOND = 1000000000;
        ALOGV("%s: previous call is not finished! waiting 1s...", __FUNCTION__);
        if (mProcessCaptureResultLock.timedLock(/* 1s */ NS_TO_SECOND) != OK) {
            ALOGE("%s: cannot acquire lock in 1s, cannot proceed", __FUNCTION__);
            return;
        }
    }
    if (tryWriteFmq && mResultMetadataQueue->availableToWrite() > 0) {
        for (CaptureResult& result : results) {
            CameraMetadata& md = result.result;
            if (!md.metadata.empty()) {
                if (mResultMetadataQueue->write(reinterpret_cast<int8_t*>(md.metadata.data()),
                                                md.metadata.size())) {
                    result.fmqResultSize = md.metadata.size();
                    md.metadata.resize(0);
                } else {
                    ALOGW("%s: couldn't utilize fmq, fall back to hwbinder", __FUNCTION__);
                    result.fmqResultSize = 0;
                }
            } else {
                result.fmqResultSize = 0;
            }
        }
    }
    auto status = mCallback->processCaptureResult(results);
    if (!status.isOk()) {
        ALOGE("%s: processCaptureResult ERROR : %d:%d", __FUNCTION__, status.getExceptionCode(),
              status.getServiceSpecificError());
        closeUnlocked(false);
    }

    mProcessCaptureResultLock.unlock();
}

int AutomotiveCameraDeviceSession::waitForV4L2BufferReturnLocked(std::unique_lock<std::mutex>& lk) {
    ATRACE_CALL();
    auto timeout = std::chrono::seconds(kBufferWaitTimeoutSec);
    mLock.unlock();
    auto st = mV4L2BufferReturned.wait_for(lk, timeout);
    // Here we introduce an order where mV4l2BufferLock is acquired before mLock, while
    // the normal lock acquisition order is reversed. This is fine because in most of
    // cases we are protected by mInterfaceLock. The only thread that can cause deadlock
    // is the OutputThread, where we do need to make sure we don't acquire mLock then
    // mV4l2BufferLock
    mLock.lock();
    if (st == std::cv_status::timeout) {
        ALOGE("%s: wait for V4L2 buffer return timeout!", __FUNCTION__);
        return -1;
    }
    return 0;
}

bool AutomotiveCameraDeviceSession::supportOfflineLocked(int32_t streamId) {
    const Stream& stream = mStreamMap[streamId];
    if (stream.format == PixelFormat::BLOB &&
        static_cast<int32_t>(stream.dataSpace) == static_cast<int32_t>(Dataspace::JFIF)) {
        return true;
    }
    // TODO: support YUV output stream?
    return false;
}

bool AutomotiveCameraDeviceSession::canDropRequest(const std::vector<int32_t>& offlineStreams,
                                                   std::shared_ptr<HalRequest> halReq) {
    for (const auto& buffer : halReq->buffers) {
        for (auto offlineStreamId : offlineStreams) {
            if (buffer.streamId == offlineStreamId) {
                return false;
            }
        }
    }
    // Only drop a request completely if it has no offline output
    return true;
}

void AutomotiveCameraDeviceSession::fillOfflineSessionInfo(
        const std::vector<int32_t>& offlineStreams,
        std::deque<std::shared_ptr<HalRequest>>& offlineReqs,
        const std::map<int, CirculatingBuffers>& circulatingBuffers,
        CameraOfflineSessionInfo* info) {
    if (info == nullptr) {
        ALOGE("%s: output info must not be null!", __FUNCTION__);
        return;
    }

    info->offlineStreams.resize(offlineStreams.size());
    info->offlineRequests.resize(offlineReqs.size());

    // Fill in offline reqs and count outstanding buffers
    for (size_t i = 0; i < offlineReqs.size(); i++) {
        info->offlineRequests[i].frameNumber = offlineReqs[i]->frameNumber;
        info->offlineRequests[i].pendingStreams.resize(offlineReqs[i]->buffers.size());
        for (size_t bIdx = 0; bIdx < offlineReqs[i]->buffers.size(); bIdx++) {
            int32_t streamId = offlineReqs[i]->buffers[bIdx].streamId;
            info->offlineRequests[i].pendingStreams[bIdx] = streamId;
        }
    }

    for (size_t i = 0; i < offlineStreams.size(); i++) {
        int32_t streamId = offlineStreams[i];
        info->offlineStreams[i].id = streamId;
        // outstanding buffers are 0 since we are doing hal buffer management and
        // offline session will ask for those buffers later
        info->offlineStreams[i].numOutstandingBuffers = 0;
        const CirculatingBuffers& bufIdMap = circulatingBuffers.at(streamId);
        info->offlineStreams[i].circulatingBufferIds.resize(bufIdMap.size());
        size_t bIdx = 0;
        for (const auto& pair : bufIdMap) {
            // Fill in bufferId
            info->offlineStreams[i].circulatingBufferIds[bIdx++] = pair.first;
        }
    }
}

Status AutomotiveCameraDeviceSession::isStreamCombinationSupported(
        const StreamConfiguration& config, const std::vector<SupportedV4L2Format>& supportedFormats,
        const ExternalCameraConfig& devCfg) {
    if (config.operationMode != StreamConfigurationMode::NORMAL_MODE) {
        ALOGE("%s: unsupported operation mode: %d", __FUNCTION__, config.operationMode);
        return Status::ILLEGAL_ARGUMENT;
    }

    if (config.streams.size() == 0) {
        ALOGE("%s: cannot configure zero stream", __FUNCTION__);
        return Status::ILLEGAL_ARGUMENT;
    }

    int numProcessedStream = 0;
    int numStallStream = 0;
    for (const auto& stream : config.streams) {
        // Check if the format/width/height combo is supported
        if (!isSupported(stream, supportedFormats, devCfg)) {
            return Status::ILLEGAL_ARGUMENT;
        }
        if (stream.format == PixelFormat::BLOB) {
            numStallStream++;
        } else {
            numProcessedStream++;
        }
    }

    if (numProcessedStream > kMaxProcessedStream) {
        ALOGE("%s: too many processed streams (expect <= %d, got %d)", __FUNCTION__,
              kMaxProcessedStream, numProcessedStream);
        return Status::ILLEGAL_ARGUMENT;
    }

    if (numStallStream > kMaxStallStream) {
        ALOGE("%s: too many stall streams (expect <= %d, got %d)", __FUNCTION__, kMaxStallStream,
              numStallStream);
        return Status::ILLEGAL_ARGUMENT;
    }

    return Status::OK;
}
void AutomotiveCameraDeviceSession::updateBufferCaches(
        const std::vector<BufferCache>& cachesToRemove) {
    Mutex::Autolock _l(mCbsLock);
    for (auto& cache : cachesToRemove) {
        auto cbsIt = mCirculatingBuffers.find(cache.streamId);
        if (cbsIt == mCirculatingBuffers.end()) {
            // The stream could have been removed
            continue;
        }
        CirculatingBuffers& cbs = cbsIt->second;
        auto it = cbs.find(cache.bufferId);
        if (it != cbs.end()) {
            sHandleImporter.freeBuffer(it->second);
            cbs.erase(it);
        } else {
            ALOGE("%s: stream %d buffer %" PRIu64 " is not cached", __FUNCTION__, cache.streamId,
                  cache.bufferId);
        }
    }
}

Status AutomotiveCameraDeviceSession::processCaptureRequestError(
        const std::shared_ptr<HalRequest>& req, std::vector<NotifyMsg>* outMsgs,
        std::vector<CaptureResult>* outResults) {
    CAMERA_ATRACE_BEGIN_WITH_PARAM("processCaptureRequestError (camera %s, frameNumber %d)",
                                   mCameraId.c_str(), req->frameNumber);
    // Return V4L2 buffer to V4L2 buffer queue
    if (!mCfg.halBufferTransferEnabled) {
        // Return V4L2 buffer to V4L2 buffer queue
        std::shared_ptr<V4L2Frame> v4l2Frame = std::static_pointer_cast<V4L2Frame>(req->frameIn);
        enqueueV4l2Frame(v4l2Frame);
    }

    if (outMsgs == nullptr) {
        notifyShutter(req->frameNumber, req->shutterTs);
        notifyError(/*frameNum*/ req->frameNumber, /*stream*/ -1, ErrorCode::ERROR_REQUEST);
    } else {
        NotifyMsg shutter;
        shutter.set<NotifyMsg::Tag::shutter>(
                ShutterMsg{.frameNumber = req->frameNumber, .timestamp = req->shutterTs});

        NotifyMsg error;
        error.set<NotifyMsg::Tag::error>(ErrorMsg{.frameNumber = req->frameNumber,
                                                  .errorStreamId = -1,
                                                  .errorCode = ErrorCode::ERROR_REQUEST});
        outMsgs->push_back(shutter);
        outMsgs->push_back(error);
    }

    // Fill output buffers
    CaptureResult result;
    result.frameNumber = req->frameNumber;
    result.partialResult = 1;
    result.inputBuffer.streamId = -1;
    result.outputBuffers.resize(req->buffers.size());
    for (size_t i = 0; i < req->buffers.size(); i++) {
        result.outputBuffers[i].streamId = req->buffers[i].streamId;
        result.outputBuffers[i].bufferId = req->buffers[i].bufferId;
        result.outputBuffers[i].status = BufferStatus::ERROR;
        if (req->buffers[i].acquireFence >= 0) {
            result.outputBuffers[i].releaseFence.fds.resize(1);
            result.outputBuffers[i].releaseFence.fds.at(0).set(req->buffers[i].acquireFence);
        }
        if (req->buffers[i].releaseFence >= 0) {
            ::close(req->buffers[i].releaseFence);
            req->buffers[i].releaseFence = -1;
        }
        if (req->buffers[i].bufPtr != nullptr) {
            native_handle_t* handle = (native_handle_t*)(req->buffers[i].bufPtr);
            native_handle_delete(handle);
        }
    }

    // update inflight records
    {
        std::lock_guard<std::mutex> lk(mInflightFramesLock);
        mInflightFrames.erase(req->frameNumber);
    }

    if (outResults == nullptr) {
        // Callback into framework
        std::vector<CaptureResult> results(1);
        results[0] = std::move(result);
        invokeProcessCaptureResultCallback(results, /* tryWriteFmq */ true);
        // freeReleaseFences(results);
    } else {
        outResults->push_back(std::move(result));
    }
    CAMERA_ATRACE_END();
    return Status::OK;
}

Status AutomotiveCameraDeviceSession::processCaptureResult(std::shared_ptr<HalRequest>& req) {
    CAMERA_ATRACE_BEGIN_WITH_PARAM("processCaptureResult (camera %s, frameNumber %d)",
                                   mCameraId.c_str(), req->frameNumber);
    // Return V4L2 buffer to V4L2 buffer queue
    if (!mCfg.halBufferTransferEnabled) {
        // Return V4L2 buffer to V4L2 buffer queue
        std::shared_ptr<V4L2Frame> v4l2Frame = std::static_pointer_cast<V4L2Frame>(req->frameIn);
        enqueueV4l2Frame(v4l2Frame);
    }

    // NotifyShutter
    notifyShutter(req->frameNumber, req->shutterTs);

    // Fill output buffers;
    std::vector<CaptureResult> results(1);
    CaptureResult& result = results[0];
    result.frameNumber = req->frameNumber;
    result.partialResult = 1;
    result.inputBuffer.streamId = -1;
    result.outputBuffers.resize(req->buffers.size());
    for (size_t i = 0; i < req->buffers.size(); i++) {
        result.outputBuffers[i].streamId = req->buffers[i].streamId;
        result.outputBuffers[i].bufferId = req->buffers[i].bufferId;
        if (req->buffers[i].fenceTimeout) {
            result.outputBuffers[i].status = BufferStatus::ERROR;
            if (req->buffers[i].acquireFence >= 0) {
                result.outputBuffers[i].releaseFence.fds.resize(1);
                result.outputBuffers[i].releaseFence.fds.at(0).set(req->buffers[i].acquireFence);
            }
            notifyError(req->frameNumber, req->buffers[i].streamId, ErrorCode::ERROR_BUFFER);
        } else {
            result.outputBuffers[i].status = BufferStatus::OK;
            // TODO: refactor
            if (req->buffers[i].acquireFence >= 0) {
                result.outputBuffers[i].releaseFence.fds.resize(1);
                result.outputBuffers[i].releaseFence.fds.at(0).set(req->buffers[i].acquireFence);
            }
            if (req->buffers[i].bufPtr != nullptr) {
                native_handle_t* handle = (native_handle_t*)(req->buffers[i].bufPtr);
                native_handle_delete(handle);
            }
        }
    }

    // Fill capture result metadata
    fillCaptureResult(req->setting, req->shutterTs);
    const camera_metadata_t* rawResult = req->setting.getAndLock();
    convertToAidl(rawResult, &result.result);
    req->setting.unlock(rawResult);

    // update inflight records
    {
        std::lock_guard<std::mutex> lk(mInflightFramesLock);
        mInflightFrames.erase(req->frameNumber);
    }

    // Callback into framework
    invokeProcessCaptureResultCallback(results, /* tryWriteFmq */ true);
    // freeReleaseFences(results);
    CAMERA_ATRACE_END();
    return Status::OK;
}

ssize_t AutomotiveCameraDeviceSession::getJpegBufferSize(int32_t width, int32_t height) const {
    // Constant from camera3.h
    const ssize_t kMinJpegBufferSize = 256 * 1024 + sizeof(CameraBlob);
    // Get max jpeg size (area-wise).
    if (mMaxJpegResolution.width == 0) {
        ALOGE("%s: No supported JPEG stream", __FUNCTION__);
        return BAD_VALUE;
    }

    // Get max jpeg buffer size
    ssize_t maxJpegBufferSize = 0;
    camera_metadata_ro_entry jpegBufMaxSize = mCameraCharacteristics.find(ANDROID_JPEG_MAX_SIZE);
    if (jpegBufMaxSize.count == 0) {
        ALOGE("%s: Can't find maximum JPEG size in static metadata!", __FUNCTION__);
        return BAD_VALUE;
    }
    maxJpegBufferSize = jpegBufMaxSize.data.i32[0];

    if (maxJpegBufferSize <= kMinJpegBufferSize) {
        ALOGE("%s: ANDROID_JPEG_MAX_SIZE (%zd) <= kMinJpegBufferSize (%zd)", __FUNCTION__,
              maxJpegBufferSize, kMinJpegBufferSize);
        return BAD_VALUE;
    }

    // Calculate final jpeg buffer size for the given resolution.
    float scaleFactor =
            ((float)(width * height)) / (mMaxJpegResolution.width * mMaxJpegResolution.height);
    ssize_t jpegBufferSize =
            scaleFactor * (maxJpegBufferSize - kMinJpegBufferSize) + kMinJpegBufferSize;
    if (jpegBufferSize > maxJpegBufferSize) {
        jpegBufferSize = maxJpegBufferSize;
    }

    return jpegBufferSize;
}
binder_status_t AutomotiveCameraDeviceSession::dump(int fd, const char** /*args*/,
                                                    uint32_t /*numArgs*/) {
    bool intfLocked = tryLock(mInterfaceLock);
    if (!intfLocked) {
        dprintf(fd, "!! AutomotiveCameraDeviceSession interface may be deadlocked !!\n");
    }

    if (isClosed()) {
        dprintf(fd, "automotive camera %s is closed\n", mCameraId.c_str());
        return STATUS_OK;
    }

    bool streaming = false;
    size_t v4L2BufferCount = 0;
    SupportedV4L2Format streamingFmt;
    {
        bool sessionLocked = tryLock(mLock);
        if (!sessionLocked) {
            dprintf(fd, "!! AutomotiveCameraDeviceSession mLock may be deadlocked !!\n");
        }
        streaming = mV4l2Streaming;
        streamingFmt = mV4l2StreamingFmt;
        v4L2BufferCount = mV4L2BufferCount;

        if (sessionLocked) {
            mLock.unlock();
        }
    }

    std::unordered_set<uint32_t> inflightFrames;
    {
        bool iffLocked = tryLock(mInflightFramesLock);
        if (!iffLocked) {
            dprintf(fd,
                    "!! AutomotiveCameraDeviceSession mInflightFramesLock may be deadlocked !!\n");
        }
        inflightFrames = mInflightFrames;
        if (iffLocked) {
            mInflightFramesLock.unlock();
        }
    }

    dprintf(fd, "Automotive camera %s, cropping type %s, %s\n", mCameraId.c_str(),
            (mCroppingType == VERTICAL) ? "vertical" : "horizontal",
            streaming ? "streaming" : "not streaming");

    if (streaming) {
        // TODO: dump fps later
        dprintf(fd, "Current V4L2 format %c%c%c%c %dx%d @ %ffps\n", streamingFmt.fourcc & 0xFF,
                (streamingFmt.fourcc >> 8) & 0xFF, (streamingFmt.fourcc >> 16) & 0xFF,
                (streamingFmt.fourcc >> 24) & 0xFF, streamingFmt.width, streamingFmt.height,
                mV4l2StreamingFps);

        size_t numDequeuedV4l2Buffers = 0;
        {
            std::lock_guard<std::mutex> lk(mV4l2BufferLock);
            numDequeuedV4l2Buffers = mNumDequeuedV4l2Buffers;
        }
        dprintf(fd, "V4L2 buffer queue size %zu, dequeued %zu\n", v4L2BufferCount,
                numDequeuedV4l2Buffers);
    }

    dprintf(fd, "In-flight frames (not sorted):");
    for (const auto& frameNumber : inflightFrames) {
        dprintf(fd, "%d, ", frameNumber);
    }
    dprintf(fd, "\n");
    mOutputThread->dump(fd);
    dprintf(fd, "\n");

    if (intfLocked) {
        mInterfaceLock.unlock();
    }

    return STATUS_OK;
}

// Start AutomotiveCameraDeviceSession::BufferRequestThread functions
AutomotiveCameraDeviceSession::BufferRequestThread::BufferRequestThread(
        std::weak_ptr<OutputThreadInterface> parent,
        std::shared_ptr<ICameraDeviceCallback> callbacks) :
      mParent(parent), mCallbacks(callbacks) {}

int AutomotiveCameraDeviceSession::BufferRequestThread::requestBufferStart(
        const std::vector<HalStreamBuffer>& bufReqs) {
    if (bufReqs.empty()) {
        ALOGE("%s: bufReqs is empty!", __FUNCTION__);
        return -1;
    }

    {
        std::lock_guard<std::mutex> lk(mLock);
        if (mRequestingBuffer) {
            ALOGE("%s: BufferRequestThread does not support more than one concurrent request!",
                  __FUNCTION__);
            return -1;
        }

        mBufferReqs = bufReqs;
        mRequestingBuffer = true;
    }
    mRequestCond.notify_one();
    return 0;
}

int AutomotiveCameraDeviceSession::BufferRequestThread::waitForBufferRequestDone(
        std::vector<HalStreamBuffer>* outBufReqs) {
    std::unique_lock<std::mutex> lk(mLock);
    if (!mRequestingBuffer) {
        ALOGE("%s: no pending buffer request!", __FUNCTION__);
        return -1;
    }

    if (mPendingReturnBufferReqs.empty()) {
        std::chrono::milliseconds timeout = std::chrono::milliseconds(kReqProcTimeoutMs);
        auto st = mRequestDoneCond.wait_for(lk, timeout);
        if (st == std::cv_status::timeout) {
            ALOGE("%s: wait for buffer request finish timeout!", __FUNCTION__);
            return -1;
        }
    }
    mRequestingBuffer = false;
    *outBufReqs = std::move(mPendingReturnBufferReqs);
    mPendingReturnBufferReqs.clear();
    return 0;
}

void AutomotiveCameraDeviceSession::BufferRequestThread::waitForNextRequest() {
    ATRACE_CALL();
    std::unique_lock<std::mutex> lk(mLock);
    int waitTimes = 0;
    while (mBufferReqs.empty()) {
        if (exitPending()) {
            return;
        }
        auto timeout = std::chrono::milliseconds(kReqWaitTimeoutMs);
        auto st = mRequestCond.wait_for(lk, timeout);
        if (st == std::cv_status::timeout) {
            waitTimes++;
            if (waitTimes == kReqWaitTimesWarn) {
                // BufferRequestThread just wait forever for new buffer request
                // But it will print some periodic warning indicating it's waiting
                ALOGV("%s: still waiting for new buffer request", __FUNCTION__);
                waitTimes = 0;
            }
        }
    }

    // Fill in BufferRequest
    mHalBufferReqs.resize(mBufferReqs.size());
    for (size_t i = 0; i < mHalBufferReqs.size(); i++) {
        mHalBufferReqs[i].streamId = mBufferReqs[i].streamId;
        mHalBufferReqs[i].numBuffersRequested = 1;
    }
}

bool AutomotiveCameraDeviceSession::BufferRequestThread::threadLoop() {
    waitForNextRequest();
    if (exitPending()) {
        return false;
    }

    ATRACE_BEGIN("AIDL requestStreamBuffers");
    BufferRequestStatus status;
    std::vector<StreamBufferRet> bufRets;
    ScopedAStatus ret = mCallbacks->requestStreamBuffers(mHalBufferReqs, &bufRets, &status);
    if (!ret.isOk()) {
        ALOGE("%s: Transaction error: %d:%d", __FUNCTION__, ret.getExceptionCode(),
              ret.getServiceSpecificError());
        return false;
    }

    std::unique_lock<std::mutex> lk(mLock);
    if (status == BufferRequestStatus::OK || status == BufferRequestStatus::FAILED_PARTIAL) {
        if (bufRets.size() != mHalBufferReqs.size()) {
            ALOGE("%s: expect %zu buffer requests returned, only got %zu", __FUNCTION__,
                  mHalBufferReqs.size(), bufRets.size());
            return false;
        }

        auto parent = mParent.lock();
        if (parent == nullptr) {
            ALOGE("%s: session has been disconnected!", __FUNCTION__);
            return false;
        }

        std::vector<int> importedFences;
        importedFences.resize(bufRets.size(), -1);
        for (size_t i = 0; i < bufRets.size(); i++) {
            int streamId = bufRets[i].streamId;
            switch (bufRets[i].val.getTag()) {
                case StreamBuffersVal::Tag::error:
                    continue;
                case StreamBuffersVal::Tag::buffers: {
                    const std::vector<StreamBuffer>& hBufs =
                            bufRets[i].val.get<StreamBuffersVal::Tag::buffers>();
                    if (hBufs.size() != 1) {
                        ALOGE("%s: expect 1 buffer returned, got %zu!", __FUNCTION__, hBufs.size());
                        return false;
                    }
                    const StreamBuffer& hBuf = hBufs[0];

                    mBufferReqs[i].bufferId = hBuf.bufferId;
                    // TODO: create a batch import API so we don't need to lock/unlock mCbsLock
                    // repeatedly?
                    lk.unlock();
                    auto handle = ::android::makeFromAidl(hBuf.buffer);
                    Status s = parent->importBuffer(streamId, hBuf.bufferId, handle,
                                                    /*out*/ &mBufferReqs[i].bufPtr);
                    native_handle_delete(handle);
                    lk.lock();

                    if (s != Status::OK) {
                        ALOGE("%s: stream %d import buffer failed!", __FUNCTION__, streamId);
                        cleanupInflightFences(importedFences, i - 1);
                        return false;
                    }
                    auto acquireFence = ::android::makeFromAidl(hBuf.acquireFence);
                    if (!sHandleImporter.importFence(acquireFence, mBufferReqs[i].acquireFence)) {
                        ALOGE("%s: stream %d import fence failed!", __FUNCTION__, streamId);
                        cleanupInflightFences(importedFences, i - 1);
                        native_handle_delete(acquireFence);
                        return false;
                    } else {
                        native_handle_delete(acquireFence);
                    }
                    importedFences[i] = mBufferReqs[i].acquireFence;
                } break;
                default:
                    ALOGE("%s: Unknown StreamBuffersVal!", __FUNCTION__);
                    return false;
            }
        }
    } else {
        ALOGE("%s: requestStreamBuffers call failed!", __FUNCTION__);
    }

    mPendingReturnBufferReqs = std::move(mBufferReqs);
    mBufferReqs.clear();

    lk.unlock();
    mRequestDoneCond.notify_one();
    return true;
}

// End AutomotiveCameraDeviceSession::BufferRequestThread functions

// Start AutomotiveCameraDeviceSession::OutputThread functions

AutomotiveCameraDeviceSession::OutputThread::OutputThread(
        std::weak_ptr<OutputThreadInterface> parent, CroppingType ct,
        const common::V1_0::helper::CameraMetadata& chars,
        std::shared_ptr<BufferRequestThread> bufReqThread) :
      mParent(parent),
      mCroppingType(ct),
      mCameraCharacteristics(chars),
      mBufferRequestThread(bufReqThread) {}

AutomotiveCameraDeviceSession::OutputThread::~OutputThread() {
    if (mIsEncoderSetup) {
        jpegEncoderDeinit();
    }
}

void AutomotiveCameraDeviceSession::OutputThread::jpegEncoderInit() {
#ifdef RK_HW_JPEG_DECODER
    auto ret = mHWJpegEncoder.prepareEncoder();
    if (!ret) {
        ALOGE("failed to prepare JPEG encoder");
        mHWJpegEncoder.flushBuffer();
    }
#endif
}

void AutomotiveCameraDeviceSession::OutputThread::jpegEncoderDeinit() {
#ifdef RK_HW_JPEG_DECODER
    mHWJpegEncoder.flushBuffer();
#endif
}

Status AutomotiveCameraDeviceSession::OutputThread::allocateIntermediateBuffers(
        const Size& v4lSize, const Size& thumbSize, const std::vector<Stream>& streams,
        uint32_t blobBufferSize) {
    std::lock_guard<std::mutex> lk(mBufferLock);
    if(!mIsEncoderSetup) {
        jpegEncoderInit();
        mIsEncoderSetup = true;
    }

    if (!mScaledNv12Frames.empty()) {
        ALOGE("%s: intermediate buffer pool has %zu inflight buffers! (expect 0)", __FUNCTION__,
              mScaledNv12Frames.size());
        return Status::INTERNAL_ERROR;
    }

    // Allocating intermediate YU12 frame
    if (mNv12Frame == nullptr || mNv12Frame->mWidth != v4lSize.width ||
        mNv12Frame->mHeight != v4lSize.height) {
        mNv12Frame.reset();
        mNv12Frame = std::make_shared<GraphicAllocatedFrame>(v4lSize.width, v4lSize.height, V4L2_PIX_FMT_NV12);
        int ret = mNv12Frame->allocate(&mNv12FrameLayout);
        if (ret != 0) {
            ALOGE("%s: allocating NV12 frame failed!", __FUNCTION__);
            return Status::INTERNAL_ERROR;
        }
    }

    // Allocating intermediate YU12 thumbnail frame
    if (mNv12ThumbFrame == nullptr || mNv12ThumbFrame->mWidth != thumbSize.width ||
        mNv12ThumbFrame->mHeight != thumbSize.height) {
        mNv12ThumbFrame.reset();
        mNv12ThumbFrame = std::make_shared<GraphicAllocatedFrame>(thumbSize.width, thumbSize.height,
                                                                  V4L2_PIX_FMT_NV12);
        int ret = mNv12ThumbFrame->allocate(&mNv12ThumbFrameLayout);
        if (ret != 0) {
            ALOGE("%s: allocating NV12 thumb frame failed!", __FUNCTION__);
            return Status::INTERNAL_ERROR;
        }
    }

    // Allocating scaled buffers
    for (const auto& stream : streams) {
        Size sz = {stream.width, stream.height};
        if (sz == v4lSize) {
            continue;  // Don't need an intermediate buffer same size as v4lBuffer
        }
        if (mIntermediateBuffers.count(sz) == 0) {
            // Create new intermediate buffer
            std::shared_ptr<AllocatedFrame> buf =
                    std::make_shared<AllocatedFrame>(stream.width, stream.height);
            int ret = buf->allocate();
            if (ret != 0) {
                ALOGE("%s: allocating intermediate NV12 frame %dx%d failed!", __FUNCTION__,
                      stream.width, stream.height);
                return Status::INTERNAL_ERROR;
            }
            mIntermediateBuffers[sz] = buf;
        }
    }

    // Remove unconfigured buffers
    auto it = mIntermediateBuffers.begin();
    while (it != mIntermediateBuffers.end()) {
        bool configured = false;
        auto sz = it->first;
        for (const auto& stream : streams) {
            if (stream.width == sz.width && stream.height == sz.height) {
                configured = true;
                break;
            }
        }
        if (configured) {
            it++;
        } else {
            it = mIntermediateBuffers.erase(it);
        }
    }

    // Allocate mute test pattern frame
    mMuteTestPatternFrame.resize(mNv12Frame->mWidth * mNv12Frame->mHeight * 3);

    mBlobBufferSize = blobBufferSize;
    return Status::OK;
}

Status AutomotiveCameraDeviceSession::OutputThread::submitRequest(
        const std::shared_ptr<HalRequest>& req) {
    std::unique_lock<std::mutex> lk(mRequestListLock);
    mRequestList.push_back(req);
    lk.unlock();
    mRequestCond.notify_one();
    return Status::OK;
}

void AutomotiveCameraDeviceSession::OutputThread::flush() {
    ATRACE_CALL();
    auto parent = mParent.lock();
    if (parent == nullptr) {
        ALOGE("%s: session has been disconnected!", __FUNCTION__);
        return;
    }

    std::unique_lock<std::mutex> lk(mRequestListLock);
    std::list<std::shared_ptr<HalRequest>> reqs = std::move(mRequestList);
    mRequestList.clear();
    if (mProcessingRequest) {
        auto timeout = std::chrono::seconds(kFlushWaitTimeoutSec);
        auto st = mRequestDoneCond.wait_for(lk, timeout);
        if (st == std::cv_status::timeout) {
            ALOGE("%s: wait for inflight request finish timeout!", __FUNCTION__);
        }
    }

    ALOGV("%s: flushing inflight requests", __FUNCTION__);
    lk.unlock();
    for (const auto& req : reqs) {
        parent->processCaptureRequestError(req);
    }
}

void AutomotiveCameraDeviceSession::OutputThread::dump(int fd) {
    std::lock_guard<std::mutex> lk(mRequestListLock);
    if (mProcessingRequest) {
        dprintf(fd, "OutputThread processing frame %d\n", mProcessingFrameNumber);
    } else {
        dprintf(fd, "OutputThread not processing any frames\n");
    }
    dprintf(fd, "OutputThread request list contains frame: ");
    for (const auto& req : mRequestList) {
        dprintf(fd, "%d, ", req->frameNumber);
    }
    dprintf(fd, "\n");
}

void AutomotiveCameraDeviceSession::OutputThread::setExifMakeModel(const std::string& make,
                                                                   const std::string& model) {
    mExifMake = make;
    mExifModel = model;
}

std::list<std::shared_ptr<HalRequest>>
AutomotiveCameraDeviceSession::OutputThread::switchToOffline() {
    ATRACE_CALL();
    auto parent = mParent.lock();
    if (parent == nullptr) {
        ALOGE("%s: session has been disconnected!", __FUNCTION__);
        return {};
    }

    std::unique_lock<std::mutex> lk(mRequestListLock);
    std::list<std::shared_ptr<HalRequest>> reqs = std::move(mRequestList);
    mRequestList.clear();
    if (mProcessingRequest) {
        auto timeout = std::chrono::seconds(kFlushWaitTimeoutSec);
        auto st = mRequestDoneCond.wait_for(lk, timeout);
        if (st == std::cv_status::timeout) {
            ALOGE("%s: wait for inflight request finish timeout!", __FUNCTION__);
        }
    }
    lk.unlock();
    clearIntermediateBuffers();
    ALOGV("%s: returning %zu request for offline processing", __FUNCTION__, reqs.size());
    return reqs;
}

int AutomotiveCameraDeviceSession::OutputThread::requestBufferStart(
        const std::vector<HalStreamBuffer>& bufs) {
    if (mBufferRequestThread == nullptr) {
        return 0;
    }
    return mBufferRequestThread->requestBufferStart(bufs);
}

int AutomotiveCameraDeviceSession::OutputThread::waitForBufferRequestDone(
        std::vector<HalStreamBuffer>* outBufs) {
    if (mBufferRequestThread == nullptr) {
        return 0;
    }
    return mBufferRequestThread->waitForBufferRequestDone(outBufs);
}

void AutomotiveCameraDeviceSession::OutputThread::waitForNextRequest(
        std::shared_ptr<HalRequest>* out) {
    ATRACE_CALL();
    if (out == nullptr) {
        ALOGE("%s: out is null", __FUNCTION__);
        return;
    }

    std::unique_lock<std::mutex> lk(mRequestListLock);
    int waitTimes = 0;
    while (mRequestList.empty()) {
        if (exitPending()) {
            return;
        }
        auto timeout = std::chrono::milliseconds(kReqWaitTimeoutMs);
        auto st = mRequestCond.wait_for(lk, timeout);
        if (st == std::cv_status::timeout) {
            waitTimes++;
            if (waitTimes == kReqWaitTimesMax) {
                // no new request, return
                return;
            }
        }
    }
    *out = mRequestList.front();
    mRequestList.pop_front();
    mProcessingRequest = true;
    mProcessingFrameNumber = (*out)->frameNumber;
}

void AutomotiveCameraDeviceSession::OutputThread::signalRequestDone() {
    std::unique_lock<std::mutex> lk(mRequestListLock);
    mProcessingRequest = false;
    mProcessingFrameNumber = 0;
    lk.unlock();
    mRequestDoneCond.notify_one();
}

int AutomotiveCameraDeviceSession::OutputThread::cropAndScaleLocked(
        std::shared_ptr<GraphicAllocatedFrame>& in, const Size& outSz, YCbCrLayout* out) {
    Size inSz = {in->mWidth, in->mHeight};

    int ret;
    if (inSz == outSz) {
        ret = in->getLayout(out);
        if (ret != 0) {
            ALOGE("%s: failed to get input image layout", __FUNCTION__);
            return ret;
        }
        return ret;
    }

    // Cropping to output aspect ratio
    IMapper::Rect inputCrop;
    ret = getCropRect(mCroppingType, inSz, outSz, &inputCrop);
    if (ret != 0) {
        ALOGE("%s: failed to compute crop rect for output size %dx%d", __FUNCTION__, outSz.width,
              outSz.height);
        return ret;
    }

    YCbCrLayout croppedLayout;
    ret = in->getCroppedLayout(inputCrop, &croppedLayout);
    if (ret != 0) {
        ALOGE("%s: failed to crop input image %dx%d to output size %dx%d", __FUNCTION__, inSz.width,
              inSz.height, outSz.width, outSz.height);
        return ret;
    }

    if ((mCroppingType == VERTICAL && inSz.width == outSz.width) ||
        (mCroppingType == HORIZONTAL && inSz.height == outSz.height)) {
        // No scale is needed
        *out = croppedLayout;
        return 0;
    }

    if (mScaledNv12Frame == nullptr || mScaledNv12Frame->mWidth != outSz.width ||
        mScaledNv12Frame->mHeight != outSz.height) {
        mScaledNv12Frame.reset();
        mScaledNv12Frame = std::make_shared<GraphicAllocatedFrame>(outSz.width, outSz.height,
                                                                   V4L2_PIX_FMT_NV12);
        int ret = mScaledNv12Frame->allocate(&mScaledNv12FrameLayout);
        if (ret != 0) {
            ALOGE("%s: allocating NV12 thumb frame failed!", __FUNCTION__);
            if (mScaledNv12Frame != nullptr) {
                mScaledNv12Frame.reset();
            }
            return ret;
        }
    }

    YCbCrLayout inputLayout;
    ret = in->getLayout(&inputLayout);
    if (ret != 0) {
        ALOGE("%s: failed to get input layout", __FUNCTION__);
        return ret;
    }

    ImageBuffer src{};
    ImageRect srcRect{};
    android::base::unique_fd fd(in->getFd());
    if (fd < 0) {
        ALOGE("%s: failed to get NV12 frame buffer fd", __FUNCTION__);
        return ret;
    }
    src.fd = fd;
    src.format = in->mFourcc;
    src.width = in->mWidth;
    src.height = in->mHeight;
    src.wstride = mNv12FrameLayout.yStride;
    src.hstride = in->mHeight;
    srcRect = {inputCrop.left, inputCrop.top,
               static_cast<int32_t>(inputCrop.width) - inputCrop.left,
               static_cast<int32_t>(inputCrop.height) - inputCrop.top};

    auto dst = src;
    fd.reset(mScaledNv12Frame->getFd());
    if (fd < 0) {
        ALOGE("%s: failed to get NV12 frame buffer fd", __FUNCTION__);
        return ret;
    }
    dst.fd = fd;
    dst.format = mScaledNv12Frame->mFourcc;
    dst.width = mScaledNv12Frame->mWidth;
    dst.height = mScaledNv12Frame->mHeight;
    dst.wstride = mScaledNv12FrameLayout.yStride;
    dst.hstride = mScaledNv12Frame->mHeight;

    auto opt = ImageOperator<RgaImageOperator>();
    if (OK != opt.crop(src, dst, srcRect)) {
        ALOGE("%s: crop and scale failed", __FUNCTION__);
        return ret;
    }

    *out = mScaledNv12FrameLayout;
    return 0;
}

int AutomotiveCameraDeviceSession::OutputThread::cropAndScaleThumbLocked(
        std::shared_ptr<GraphicAllocatedFrame>& in, const Size& outSz, YCbCrLayout* out) {
    Size inSz{in->mWidth, in->mHeight};

    if ((outSz.width * outSz.height) > (mNv12ThumbFrame->mWidth * mNv12ThumbFrame->mHeight)) {
        ALOGE("%s: Requested thumbnail size too big (%d,%d) > (%d,%d)", __FUNCTION__, outSz.width,
              outSz.height, mNv12ThumbFrame->mWidth, mNv12ThumbFrame->mHeight);
        return -1;
    }

    int ret;

    /* This will crop-and-zoom the input YUV frame to the thumbnail size
     * Based on the following logic:
     *  1) Square pixels come in, square pixels come out, therefore single
     *  scale factor is computed to either make input bigger or smaller
     *  depending on if we are upscaling or downscaling
     *  2) That single scale factor would either make height too tall or width
     *  too wide so we need to crop the input either horizontally or vertically
     *  but not both
     */

    /* Convert the input and output dimensions into floats for ease of math */
    float fWin = static_cast<float>(inSz.width);
    float fHin = static_cast<float>(inSz.height);
    float fWout = static_cast<float>(outSz.width);
    float fHout = static_cast<float>(outSz.height);

    /* Compute the one scale factor from (1) above, it will be the smaller of
     * the two possibilities. */
    float scaleFactor = std::min(fHin / fHout, fWin / fWout);

    /* Since we are crop-and-zooming (as opposed to letter/pillar boxing) we can
     * simply multiply the output by our scaleFactor to get the cropped input
     * size. Note that at least one of {fWcrop, fHcrop} is going to wind up
     * being {fWin, fHin} respectively because fHout or fWout cancels out the
     * scaleFactor calculation above.
     *
     * Specifically:
     *  if ( fHin / fHout ) < ( fWin / fWout ) we crop the sides off
     * input, in which case
     *    scaleFactor = fHin / fHout
     *    fWcrop = fHin / fHout * fWout
     *    fHcrop = fHin
     *
     * Note that fWcrop <= fWin ( because ( fHin / fHout ) * fWout < fWin, which
     * is just the inequality above with both sides multiplied by fWout
     *
     * on the other hand if ( fWin / fWout ) < ( fHin / fHout) we crop the top
     * and the bottom off of input, and
     *    scaleFactor = fWin / fWout
     *    fWcrop = fWin
     *    fHCrop = fWin / fWout * fHout
     */
    float fWcrop = scaleFactor * fWout;
    float fHcrop = scaleFactor * fHout;

    /* Convert to integer and truncate to an even number */
    Size cropSz = {.width = 2 * static_cast<int32_t>(fWcrop / 2.0f),
                   .height = 2 * static_cast<int32_t>(fHcrop / 2.0f)};

    /* Convert to a centered rectange with even top/left */
    IMapper::Rect inputCrop{.left = 2 * static_cast<int32_t>((inSz.width - cropSz.width) / 4),
                            .top = 2 * static_cast<int32_t>((inSz.height - cropSz.height) / 4),
                            .width = static_cast<int32_t>(cropSz.width),
                            .height = static_cast<int32_t>(cropSz.height)};

    if ((inputCrop.top < 0) || (inputCrop.top >= static_cast<int32_t>(inSz.height)) ||
        (inputCrop.left < 0) || (inputCrop.left >= static_cast<int32_t>(inSz.width)) ||
        (inputCrop.width <= 0) ||
        (inputCrop.width + inputCrop.left > static_cast<int32_t>(inSz.width)) ||
        (inputCrop.height <= 0) ||
        (inputCrop.height + inputCrop.top > static_cast<int32_t>(inSz.height))) {
        ALOGE("%s: came up with really wrong crop rectangle", __FUNCTION__);
        ALOGE("%s: input layout %dx%d to for output size %dx%d", __FUNCTION__, inSz.width,
              inSz.height, outSz.width, outSz.height);
        ALOGE("%s: computed input crop +%d,+%d %dx%d", __FUNCTION__, inputCrop.left, inputCrop.top,
              inputCrop.width, inputCrop.height);
        return -1;
    }

    YCbCrLayout inputLayout;
    ret = in->getLayout(&inputLayout);
    if (ret != 0) {
        ALOGE("%s: failed to get input layout", __FUNCTION__);
        return ret;
    }

    ImageBuffer src{};
    ImageRect srcRect{};
    android::base::unique_fd fd(in->getFd());
    if (fd < 0) {
        ALOGE("%s: failed to get NV12 frame buffer fd", __FUNCTION__);
        return ret;
    }
    src.fd = fd;
    src.format = in->mFourcc;
    src.width = in->mWidth;
    src.height = in->mHeight;
    src.wstride = inputLayout.yStride;
    src.hstride = in->mHeight;
    srcRect = {inputCrop.left, inputCrop.top,
               static_cast<int32_t>(inputCrop.width) - inputCrop.left,
               static_cast<int32_t>(inputCrop.height) - inputCrop.top};

    auto dst = src;
    fd.reset(mNv12ThumbFrame->getFd());
    if (fd < 0) {
        ALOGE("%s: failed to get NV12 frame buffer fd", __FUNCTION__);
        return ret;
    }
    dst.fd = fd;
    dst.format = mNv12ThumbFrame->mFourcc;
    dst.width = mNv12ThumbFrame->mWidth;
    dst.height = mNv12ThumbFrame->mHeight;
    dst.wstride = mNv12ThumbFrameLayout.yStride;
    dst.hstride = mNv12ThumbFrame->mHeight;

    auto opt = ImageOperator<RgaImageOperator>();
    if (OK != opt.crop(src, dst, srcRect)) {
        ALOGE("%s: crop and scale failed", __FUNCTION__);
        return ret;
    }

    *out = mNv12ThumbFrameLayout;

    return 0;
}

#ifdef RK_HW_JPEG_DECODER
static int fillRkExifInfo(const common::V1_0::helper::CameraMetadata& setting,
                          RkExifInfo& exifInfo) {
    char maker_value[PROPERTY_VALUE_MAX] = {0};
    char model_value[PROPERTY_VALUE_MAX] = {0};
    char sMaker[256];
    char sModel[256];

    property_get("ro.product.manufacturer", maker_value, "rockchip");
    property_get("ro.product.model", model_value, "rockchip_mid");
    memcpy(sMaker, maker_value, strlen(maker_value));
    memcpy(sModel, model_value, strlen(model_value));
    exifInfo.maker = sMaker;
    exifInfo.makerchars = ALIGN(strlen(maker_value) + 1,
                                4);  // gallery can't get the maker if maker value longer than 4byte
    exifInfo.modelstr = sModel;
    exifInfo.modelchars =
            ALIGN(strlen(model_value) + 1,
                  4);  // gallery can't get the tag if the value longer than 4byte, need fix

    if (setting.exists(ANDROID_JPEG_ORIENTATION)) {
        camera_metadata_ro_entry entry = setting.find(ANDROID_JPEG_ORIENTATION);
        exifInfo.Orientation = entry.data.i32[0];
    } else {
        ALOGV("%s: ANDROID_JPEG_ORIENTATION not set", __FUNCTION__);
        exifInfo.Orientation = 0;
    }

    char date_time[PROPERTY_VALUE_MAX] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    memcpy(exifInfo.DateTime, date_time, 20);

    if (setting.exists(ANDROID_SENSOR_EXPOSURE_TIME)) {
        camera_metadata_ro_entry entry = setting.find(ANDROID_SENSOR_EXPOSURE_TIME);
        exifInfo.ExposureTime.num = static_cast<uint32_t>(entry.data.i64[0] >> 32);
        exifInfo.ExposureTime.denom = static_cast<uint32_t>(entry.data.i64[0]);
    } else {
        ALOGV("%s: ANDROID_SENSOR_EXPOSURE_TIME not set", __FUNCTION__);
        exifInfo.ExposureTime.num = 0;
        exifInfo.ExposureTime.denom = 0;
    }

    if (setting.exists(ANDROID_LENS_APERTURE)) {
        camera_metadata_ro_entry entry = setting.find(ANDROID_LENS_APERTURE);
        exifInfo.ApertureFNumber.num = static_cast<uint32_t>(entry.data.i64[0] >> 32);
        exifInfo.ApertureFNumber.denom = static_cast<uint32_t>(entry.data.i64[0]);
        exifInfo.ApertureValue.num = static_cast<uint32_t>(entry.data.i64[0] >> 32);
        exifInfo.ApertureValue.denom = static_cast<uint32_t>(entry.data.i64[0]);
    } else {
        ALOGV("%s: ANDROID_LENS_APERTURE not set", __FUNCTION__);
        exifInfo.ApertureFNumber.num = 0;
        exifInfo.ApertureFNumber.denom = 0;
        exifInfo.ApertureValue.num = 0;
        exifInfo.ApertureValue.denom = 0;
    }

    if (setting.exists(ANDROID_LENS_APERTURE)) {
        camera_metadata_ro_entry entry = setting.find(ANDROID_LENS_APERTURE);
        exifInfo.ApertureFNumber.num = static_cast<uint32_t>(entry.data.i64[0] >> 32);
        exifInfo.ApertureFNumber.denom = static_cast<uint32_t>(entry.data.i64[0]);
    } else {
        ALOGV("%s: ANDROID_LENS_APERTURE not set", __FUNCTION__);
        exifInfo.ApertureFNumber.num = 0;
        exifInfo.ApertureFNumber.denom = 0;
    }

    if (setting.exists(ANDROID_SENSOR_SENSITIVITY)) {
        camera_metadata_ro_entry entry = setting.find(ANDROID_SENSOR_SENSITIVITY);
        int32_t iso = entry.data.i32[0];
        if (setting.exists(ANDROID_CONTROL_POST_RAW_SENSITIVITY_BOOST)) {
            camera_metadata_ro_entry boost_entry =
                    setting.find(ANDROID_CONTROL_POST_RAW_SENSITIVITY_BOOST);
            if (boost_entry.count > 0) {
                iso = iso * boost_entry.data.i32[0] / 100;
            }
        }
        exifInfo.ISOSpeedRatings = iso;
    } else {
        ALOGV("%s: ANDROID_SENSOR_SENSITIVITY not set", __FUNCTION__);
        exifInfo.ISOSpeedRatings = 0;
    }

    exifInfo.CompressedBitsPerPixel.num = 0x4;
    exifInfo.CompressedBitsPerPixel.denom = 0x1;

    if (setting.exists(ANDROID_SENSOR_EXPOSURE_TIME)) {
        camera_metadata_ro_entry entry = setting.find(ANDROID_SENSOR_EXPOSURE_TIME);
        exifInfo.ShutterSpeedValue.num = static_cast<uint32_t>(entry.data.i64[0] >> 32);
        exifInfo.ShutterSpeedValue.denom = static_cast<uint32_t>(entry.data.i64[0]);
    } else {
        ALOGV("%s: ANDROID_SENSOR_EXPOSURE_TIME not set", __FUNCTION__);
        exifInfo.ShutterSpeedValue.num = 0;
        exifInfo.ShutterSpeedValue.denom = 0;
    }

    exifInfo.ExposureBiasValue.num = 0;
    exifInfo.ExposureBiasValue.denom = 100;

    exifInfo.MaxApertureValue.num = 0;
    exifInfo.MaxApertureValue.denom = 0;

    exifInfo.MeteringMode = 0;
    exifInfo.Flash = 0;

    if (setting.exists(ANDROID_LENS_FOCAL_LENGTH)) {
        camera_metadata_ro_entry entry = setting.find(ANDROID_LENS_FOCAL_LENGTH);
        exifInfo.FocalLength.num = static_cast<uint32_t>(entry.data.i64[0] >> 32);
        exifInfo.FocalLength.denom = static_cast<uint32_t>(entry.data.i64[0]);
    } else {
        ALOGV("%s: ANDROID_LENS_FOCAL_LENGTH not set", __FUNCTION__);
        exifInfo.FocalLength.num = 0;
        exifInfo.FocalLength.denom = 0;
    }

    exifInfo.FocalPlaneXResolution.num = EXIF_DEF_RESOLUTION_NUM;
    exifInfo.FocalPlaneXResolution.denom = EXIF_DEF_RESOLUTION_NUM;
    exifInfo.FocalPlaneYResolution.num = EXIF_DEF_RESOLUTION_NUM;
    exifInfo.FocalPlaneYResolution.denom = EXIF_DEF_RESOLUTION_NUM;

    exifInfo.SensingMethod = 2;  // 2 means 1 chip color area sensor
    exifInfo.FileSource = 3;     // 3 means the image source is digital still camera

    exifInfo.CustomRendered = 0;

    if (setting.exists(ANDROID_CONTROL_AE_MODE)) {
        camera_metadata_ro_entry entry = setting.find(ANDROID_CONTROL_AE_MODE);
        exifInfo.ExposureMode = entry.data.i32[0];
    } else {
        ALOGV("%s: ANDROID_CONTROL_AE_MODE not set", __FUNCTION__);
        exifInfo.ExposureMode = 0;
    }

    if (setting.exists(ANDROID_CONTROL_AWB_MODE)) {
        camera_metadata_ro_entry entry = setting.find(ANDROID_CONTROL_AWB_MODE);
        exifInfo.WhiteBalance = entry.data.i32[0];
    } else {
        ALOGV("%s: ANDROID_CONTROL_AWB_MODE not set", __FUNCTION__);
        exifInfo.WhiteBalance = 0;
    }

    if (setting.exists(ANDROID_SCALER_CROP_REGION)) {
        camera_metadata_ro_entry entry = setting.find(ANDROID_SCALER_CROP_REGION);
        exifInfo.DigitalZoomRatio.num = static_cast<uint32_t>(entry.data.i64[0] >> 32);
        exifInfo.DigitalZoomRatio.denom = static_cast<uint32_t>(entry.data.i64[0]);
    } else {
        ALOGV("%s: ANDROID_SCALER_CROP_REGION not set", __FUNCTION__);
        exifInfo.DigitalZoomRatio.num = 0;
        exifInfo.DigitalZoomRatio.denom = 0;
    }

    exifInfo.SceneCaptureType = 0;
    exifInfo.makernote = NULL;
    exifInfo.makernotechars = 0;

    const char subsecTime[] = "1000";
    memcpy(exifInfo.subsec_time, subsecTime, 8);

    return 0;
}
#endif

int AutomotiveCameraDeviceSession::OutputThread::createJpegLocked(
        HalStreamBuffer& halBuf, const common::V1_0::helper::CameraMetadata& setting) {
    ATRACE_CALL();
    int ret;
    auto lfail = [&](auto... args) {
        ALOGE(args...);

        return 1;
    };
    auto parent = mParent.lock();
    if (parent == nullptr) {
        ALOGE("%s: session has been disconnected!", __FUNCTION__);
        return 1;
    }

    ALOGV("%s: HAL buffer sid: %d bid: %" PRIu64 " w: %u h: %u", __FUNCTION__, halBuf.streamId,
          static_cast<uint64_t>(halBuf.bufferId), halBuf.width, halBuf.height);
    ALOGV("%s: HAL buffer fmt: %x usage: %" PRIx64 " ptr: %p", __FUNCTION__, halBuf.format,
          static_cast<uint64_t>(halBuf.usage), halBuf.bufPtr);
    ALOGV("%s: NV12 buffer %d x %d", __FUNCTION__, mNv12Frame->mWidth, mNv12Frame->mHeight);

    int jpegQuality, thumbQuality;
    Size thumbSize;
    bool outputThumbnail = true;

    if (setting.exists(ANDROID_JPEG_QUALITY)) {
        camera_metadata_ro_entry entry = setting.find(ANDROID_JPEG_QUALITY);
        jpegQuality = entry.data.u8[0];
    } else {
        return lfail("%s: ANDROID_JPEG_QUALITY not set", __FUNCTION__);
    }

    if (setting.exists(ANDROID_JPEG_THUMBNAIL_QUALITY)) {
        camera_metadata_ro_entry entry = setting.find(ANDROID_JPEG_THUMBNAIL_QUALITY);
        thumbQuality = entry.data.u8[0];
    } else {
        return lfail("%s: ANDROID_JPEG_THUMBNAIL_QUALITY not set", __FUNCTION__);
    }

    if (setting.exists(ANDROID_JPEG_THUMBNAIL_SIZE)) {
        camera_metadata_ro_entry entry = setting.find(ANDROID_JPEG_THUMBNAIL_SIZE);
        thumbSize = Size{.width = entry.data.i32[0], .height = entry.data.i32[1]};
        if (thumbSize.width == 0 && thumbSize.height == 0) {
            outputThumbnail = false;
        }
    } else {
        return lfail("%s: ANDROID_JPEG_THUMBNAIL_SIZE not set", __FUNCTION__);
    }

    /* Cropped and scaled YU12 buffer for main and thumbnail */
    Size jpegSize{halBuf.width, halBuf.height};

    /* Compute temporary buffer sizes accounting for the following:
     * thumbnail can't exceed APP1 size of 64K
     * main image needs to hold APP1, headers, and at most a poorly
     * compressed image */
    const ssize_t maxThumbCodeSize = 64 * 1024;
    const ssize_t maxJpegCodeSize = mBlobBufferSize == 0
            ? parent->getJpegBufferSize(jpegSize.width, jpegSize.height)
            : mBlobBufferSize;

    /* Check that getJpegBufferSize did not return an error */
    if (maxJpegCodeSize < 0) {
        return lfail("%s: getJpegBufferSize returned %zd", __FUNCTION__, maxJpegCodeSize);
    }

    /* Hold actual thumbnail and main image code sizes */
    size_t thumbCodeSize = 0, jpegCodeSize = 0;
    /* Temporary thumbnail code buffer */
    std::vector<uint8_t> thumbCode(outputThumbnail ? maxThumbCodeSize : 0);

#ifndef RK_HW_JPEG_DECODER
    YCbCrLayout nv12Main;
    YCbCrLayout nv12Thumb;

    if (outputThumbnail) {
        ret = cropAndScaleThumbLocked(mNv12Frame, thumbSize, &nv12Thumb);

        if (ret != 0) {
            return lfail("%s: crop and scale thumbnail failed!", __FUNCTION__);
        }
    }

    /* Scale and crop main jpeg */
    ret = cropAndScaleLocked(mNv12Frame, jpegSize, &nv12Main);

    if (ret != 0) {
        return lfail("%s: crop and scale main failed!", __FUNCTION__);
    }

    /* Encode the thumbnail image */
    if (outputThumbnail) {
        ret = encodeJpegNV12(thumbSize, nv12Thumb, thumbQuality, 0, 0, &thumbCode[0],
                             maxThumbCodeSize, thumbCodeSize);

        if (ret != 0) {
            return lfail("%s: thumbnail encodeJpegYU12 failed with %d", __FUNCTION__, ret);
        }
    }

    /* Combine camera characteristics with request settings to form EXIF
     * metadata */
    common::V1_0::helper::CameraMetadata meta(mCameraCharacteristics);
    meta.append(setting);

    /* Generate EXIF object */
    std::unique_ptr<ExifUtils> utils(ExifUtils::create());
    /* Make sure it's initialized */
    utils->initialize();

    utils->setFromMetadata(meta, jpegSize.width, jpegSize.height);
    utils->setMake(mExifMake);
    utils->setModel(mExifModel);

    ret = utils->generateApp1(outputThumbnail ? &thumbCode[0] : nullptr, thumbCodeSize);

    if (!ret) {
        return lfail("%s: generating APP1 failed", __FUNCTION__);
    }

    /* Get internal buffer */
    size_t exifDataSize = utils->getApp1Length();
    const uint8_t* exifData = utils->getApp1Buffer();

    /* Lock the HAL jpeg code buffer */
    void* bufPtr = sHandleImporter.lock(*(halBuf.bufPtr), static_cast<uint64_t>(halBuf.usage),
                                        maxJpegCodeSize);

    if (!bufPtr) {
        return lfail("%s: could not lock %zu bytes", __FUNCTION__, maxJpegCodeSize);
    }

    /* Encode the main jpeg image */
    ret = encodeJpegNV12(jpegSize, nv12Main, jpegQuality, exifData, exifDataSize, bufPtr,
                         maxJpegCodeSize, jpegCodeSize);

    /* TODO: Not sure this belongs here, maybe better to pass jpegCodeSize out
     * and do this when returning buffer to parent */
    CameraBlob blob{CameraBlobId::JPEG, static_cast<int32_t>(jpegCodeSize)};
    void* blobDst = reinterpret_cast<void*>(reinterpret_cast<uintptr_t>(bufPtr) + maxJpegCodeSize -
                                            sizeof(CameraBlob));
    memcpy(blobDst, &blob, sizeof(CameraBlob));

    /* Unlock the HAL jpeg code buffer */
    int relFence = sHandleImporter.unlock(*(halBuf.bufPtr));
    if (relFence >= 0) {
        halBuf.acquireFence = relFence;
    }

    /* Check if our JPEG actually succeeded */
    if (ret != 0) {
        return lfail("%s: encodeJpegYU12 failed with %d", __FUNCTION__, ret);
    }

#else
    MpiJpegEncoder::EncInInfo encInInfo;
    MpiJpegEncoder::EncOutInfo encOutInfo;

    memset(&encInInfo, 0, sizeof(MpiJpegEncoder::EncInInfo));
    memset(&encOutInfo, 0, sizeof(MpiJpegEncoder::EncOutInfo));

    encInInfo.inputPhyAddr = mNv12Frame->getFd();
    encInInfo.inputVirAddr = (unsigned char*)mNv12FrameLayout.y;
    encInInfo.width = jpegSize.width;
    encInInfo.height = jpegSize.height;
    encInInfo.format = MpiJpegEncoder::INPUT_FMT_YUV420SP;
    encInInfo.qLvl = jpegQuality;
    encInInfo.doThumbNail = outputThumbnail;
    encInInfo.thumbWidth = thumbSize.width;
    encInInfo.thumbHeight = thumbSize.height;
    encInInfo.thumbQLvl = thumbQuality;

    RkExifInfo exifInfo;
    exifInfo.InputWidth = jpegSize.width;
    exifInfo.InputHeight = jpegSize.height;
    if (fillRkExifInfo(setting, exifInfo) != 0) {
        return lfail("%s: get exif info failed", __FUNCTION__);
    }
    encInInfo.exifInfo = &exifInfo;

    void* bufPtr = sHandleImporter.lock(*(halBuf.bufPtr), static_cast<uint64_t>(halBuf.usage),
                                        maxJpegCodeSize);
    if (!bufPtr) {
        return lfail("%s: could not lock %zu bytes", __FUNCTION__, maxJpegCodeSize);
    }

    encOutInfo.outputPhyAddr = (*halBuf.bufPtr)->data[0];
    encOutInfo.outputVirAddr = (unsigned char*)bufPtr;
    encOutInfo.outBufLen = maxJpegCodeSize;

    ret = mHWJpegEncoder.encode(&encInInfo, &encOutInfo);
    if (ret == false || encOutInfo.outBufLen <= 0) {
        return lfail("%s: encodeJpegYU12 failed with %d", __FUNCTION__, ret);
    }

    /* Unlock the HAL jpeg code buffer */
    int relFence = sHandleImporter.unlock(*(halBuf.bufPtr));
    if (relFence >= 0) {
        halBuf.acquireFence = relFence;
    }
#endif

    ALOGV("%s: encoded JPEG (ret:%d) with Q:%d max size: %zu", __FUNCTION__, ret, jpegQuality,
          maxJpegCodeSize);

    return 0;
}

void AutomotiveCameraDeviceSession::OutputThread::clearIntermediateBuffers() {
    std::lock_guard<std::mutex> lk(mBufferLock);
    mNv12Frame.reset();
    mNv12ThumbFrame.reset();
    mScaledNv12Frame.reset();
    mIntermediateBuffers.clear();
    mMuteTestPatternFrame.clear();
    mBlobBufferSize = 0;
}

bool AutomotiveCameraDeviceSession::OutputThread::threadLoop() {
    std::shared_ptr<HalRequest> req;
    auto parent = mParent.lock();
    if (parent == nullptr) {
        ALOGE("%s: session has been disconnected!", __FUNCTION__);
        return false;
    }

    // TODO: maybe we need to setup a sensor thread to dq/enq v4l frames
    //       regularly to prevent v4l buffer queue filled with stale buffers
    //       when app doesn't program a preview request
    waitForNextRequest(&req);
    if (req == nullptr) {
        // No new request, wait again
        return true;
    }

    auto onDeviceError = [&](auto... args) {
        ALOGE(args...);
        parent->notifyError(req->frameNumber, /*stream*/ -1, ErrorCode::ERROR_DEVICE);
        signalRequestDone();
        return false;
    };

    if (req->frameIn->mFourcc != V4L2_PIX_FMT_NV16 && req->frameIn->mFourcc != V4L2_PIX_FMT_NV61 &&
        req->frameIn->mFourcc != V4L2_PIX_FMT_UYVY && req->frameIn->mFourcc != V4L2_PIX_FMT_VYUY &&
        req->frameIn->mFourcc != V4L2_PIX_FMT_YUYV && req->frameIn->mFourcc != V4L2_PIX_FMT_YVYU &&
        req->frameIn->mFourcc != V4L2_PIX_FMT_NV12 && req->frameIn->mFourcc != V4L2_PIX_FMT_NV21) {
        return onDeviceError("%s: do not support V4L2 format %c%c%c%c", __FUNCTION__,
                             req->frameIn->mFourcc & 0xFF, (req->frameIn->mFourcc >> 8) & 0xFF,
                             (req->frameIn->mFourcc >> 16) & 0xFF,
                             (req->frameIn->mFourcc >> 24) & 0xFF);
    }

    auto idx = std::static_pointer_cast<V4L2Frame>(req->frameIn)->mBufferIndex;
    AutomotiveCameraDeviceSession* session =
            static_cast<AutomotiveCameraDeviceSession*>(parent.get());

    if (!session->mCfg.halBufferTransferEnabled) {
        int res = requestBufferStart(req->buffers);
        if (res != 0) {
            ALOGE("%s: send BufferRequest failed! res %d", __FUNCTION__, res);
            return onDeviceError("%s: failed to send buffer request!", __FUNCTION__);
        }
    }

    std::unique_lock<std::mutex> lk(mBufferLock);
    // Convert input V4L2 frame to YU12 of the same size
    // TODO: see if we can save some computation by converting to YV12 here
    uint8_t* inData;
    size_t inDataSize;
    if (!session->mCfg.halBufferTransferEnabled) {
        if (req->frameIn->getData(&inData, &inDataSize) != 0) {
            lk.unlock();
            return onDeviceError("%s: V4L2 buffer map failed", __FUNCTION__);
        }
    }

    // Process camera mute state
    auto testPatternMode = req->setting.find(ANDROID_SENSOR_TEST_PATTERN_MODE);
    if (testPatternMode.count == 1) {
        if (mCameraMuted != (testPatternMode.data.u8[0] != ANDROID_SENSOR_TEST_PATTERN_MODE_OFF)) {
            mCameraMuted = !mCameraMuted;
            // Get solid color for test pattern, if any was set
            if (testPatternMode.data.u8[0] == ANDROID_SENSOR_TEST_PATTERN_MODE_SOLID_COLOR) {
                auto entry = req->setting.find(ANDROID_SENSOR_TEST_PATTERN_DATA);
                if (entry.count == 4) {
                    // Update the mute frame if the pattern color has changed
                    if (memcmp(entry.data.i32, mTestPatternData, sizeof(mTestPatternData)) != 0) {
                        memcpy(mTestPatternData, entry.data.i32, sizeof(mTestPatternData));
                        // Fill the mute frame with the solid color, use only 8 MSB of RGGB as RGB
                        for (int i = 0; i < mMuteTestPatternFrame.size(); i += 3) {
                            mMuteTestPatternFrame[i] = entry.data.i32[0] >> 24;
                            mMuteTestPatternFrame[i + 1] = entry.data.i32[1] >> 24;
                            mMuteTestPatternFrame[i + 2] = entry.data.i32[3] >> 24;
                        }
                    }
                }
            }
        }
    }

    if (!session->mCfg.halBufferTransferEnabled) {
        CAMERA_ATRACE_BEGIN_WITH_PARAM("Wait for BufferRequest done (camera %s, frameNumber %d)",
                                       session->mCameraId.c_str(), req->frameNumber);
        int res = waitForBufferRequestDone(&req->buffers);
        CAMERA_ATRACE_END();

        if (res != 0) {
            ALOGE("%s: wait for BufferRequest done failed! res %d", __FUNCTION__, res);
            lk.unlock();
            return onDeviceError("%s: failed to process buffer request error!", __FUNCTION__);
        }
    }

    ALOGV("%s processing new request", __FUNCTION__);
    const int kSyncWaitTimeoutMs = 500;

    CAMERA_ATRACE_BEGIN_WITH_PARAM("Process hal buffers (camera %s, frameNumber %d)",
                                   session->mCameraId.c_str(), req->frameNumber);

    for (auto& halBuf : req->buffers) {
        if (!session->mCfg.halBufferTransferEnabled) {
            if (*(halBuf.bufPtr) == nullptr) {
                ALOGW("%s: buffer for stream %d missing", __FUNCTION__, halBuf.streamId);
                halBuf.fenceTimeout = true;
            } else if (halBuf.acquireFence >= 0) {
                int ret = sync_wait(halBuf.acquireFence, kSyncWaitTimeoutMs);
                if (ret) {
                    halBuf.fenceTimeout = true;
                } else {
                    ::close(halBuf.acquireFence);
                    halBuf.acquireFence = -1;
                }
            }

            if (halBuf.fenceTimeout) {
                continue;
            }
        }

        ALOGV("%s: hal format %c%c%c%c!", __FUNCTION__, static_cast<int>(halBuf.format) & 0xFF,
              (static_cast<int>(halBuf.format) >> 8) & 0xFF,
              (static_cast<int>(halBuf.format) >> 16) & 0xFF,
              (static_cast<int>(halBuf.format) >> 24) & 0xFF);

        if (session->mCfg.halBufferTransferEnabled) {
            if (halBuf.format == PixelFormat::BLOB) {
                if (halBuf.releaseFence >= 0) {
                    auto opt = ImageOperator<RgaImageOperator>();
                    if (OK != opt.sync(halBuf.releaseFence)) {
                        lk.unlock();
                        return onDeviceError("%s: NV12 frame release failed!", __FUNCTION__);
                    } else {
                        halBuf.releaseFence = -1;
                    }
                }

                auto ret = createJpegLocked(halBuf, req->setting);
                if (ret != 0) {
                    lk.unlock();
                    return onDeviceError("%s: createJpegLocked failed with %d", __FUNCTION__, ret);
                }
                continue;
            } else {
                halBuf.acquireFence = halBuf.releaseFence;
                halBuf.releaseFence = -1;
                continue;
            }
        } else {
            ImageRect srcRect{};
            ImageTransform transform;
            int ret = session->requestSettingsProcess(halBuf, req->setting, srcRect, transform);
            if (ret) {
                lk.unlock();
                return onDeviceError("%s: get image operation from request setting falied %d",
                                     __FUNCTION__, ret);
            }

            switch (halBuf.format) {
                case PixelFormat::BLOB: {
                    ALOGV("%s: outLayout y %p cb %p cr %p y_str %d c_str %d c_step %d",
                          __FUNCTION__, mNv12FrameLayout.y, mNv12FrameLayout.cb,
                          mNv12FrameLayout.cr, mNv12FrameLayout.yStride, mNv12FrameLayout.cStride,
                          mNv12FrameLayout.chromaStep);
                    ALOGV("%s: converting to format %c%c%c%c", __FUNCTION__,
                          mNv12Frame->mFourcc & 0xFF, (mNv12Frame->mFourcc >> 8) & 0xFF,
                          (mNv12Frame->mFourcc >> 16) & 0xFF, (mNv12Frame->mFourcc >> 24) & 0xFF);

                    ImageBuffer dst{};
                    dst.fd = mNv12Frame->getFd();
                    dst.format = mNv12Frame->mFourcc;
                    dst.width = mNv12Frame->mWidth;
                    dst.height = mNv12Frame->mHeight;
                    dst.wstride = mNv12FrameLayout.yStride;
                    dst.hstride = mNv12Frame->mHeight;

                    auto src = dst;
                    src.format = req->frameIn->mFourcc;
                    auto it =
                            std::find_if(session->mGraphBuffers.begin(),
                                         session->mGraphBuffers.end(), [&](const auto& b) -> bool {
                                             return (uint64_t)b.get() == idx;
                                         });
                    if (it != session->mGraphBuffers.end()) {
                        src.fd =
                                reinterpret_cast<GrallocFrameBuffer*>(it->get())->plane()->fd.Get();
                        src.format = it->get()->fourcc();
                        src.width = it->get()->width();
                        src.height = it->get()->height();
                        src.wstride = it->get()->stride();
                        src.hstride = it->get()->height();
                    } else {
                        lk.unlock();
                        return onDeviceError("%s: invalid rvcam buffer index %llu!", __FUNCTION__,
                                             idx);
                    }

                    ImageBuffer pat{};
                    int usage = 0;
                    auto opt = ImageOperator<RgaImageOperator>();
                    if (OK !=
                        opt.process(src, dst, pat, srcRect, {}, {}, 1, NULL, usage | transform)) {
                        lk.unlock();
                        return onDeviceError("%s: scale or crop failed!", __FUNCTION__);
                    }

                    int ret = createJpegLocked(halBuf, req->setting);
                    if (ret != 0) {
                        lk.unlock();
                        return onDeviceError("%s: createJpegLocked failed with %d", __FUNCTION__,
                                             ret);
                    }
                } break;
                case PixelFormat::YCBCR_420_888:
                case PixelFormat::YCRCB_420_SP:
                case PixelFormat::YV12: {
#if ANDROID_VERSION >= 15
                    ::android::Rect outRect{0, 0, static_cast<int32_t>(halBuf.width),
                                          static_cast<int32_t>(halBuf.height)};
                    android_ycbcr outLayout =
                            sHandleImporter.lockYCbCr(*(halBuf.bufPtr),
                                                      static_cast<uint64_t>(halBuf.usage), outRect);
                    ALOGV("%s: outLayout y %p cb %p cr %p y_str %zu c_str %zu c_step %zu",
                          __FUNCTION__, outLayout.y, outLayout.cb, outLayout.cr, outLayout.ystride,
                          outLayout.cstride, outLayout.chroma_step);
#else
                    IMapper::Rect outRect{0, 0, static_cast<int32_t>(halBuf.width),
                                          static_cast<int32_t>(halBuf.height)};
                    YCbCrLayout outLayout =
                            sHandleImporter.lockYCbCr(*(halBuf.bufPtr),
                                                      static_cast<uint64_t>(halBuf.usage), outRect);
                    ALOGV("%s: outLayout y %p cb %p cr %p y_str %d c_str %d c_step %d",
                          __FUNCTION__, outLayout.y, outLayout.cb, outLayout.cr, outLayout.yStride,
                          outLayout.cStride, outLayout.chromaStep);
#endif
                    // Convert to output buffer size/format
                    uint32_t outputFourcc = getFourCcFromLayout(outLayout);
                    ALOGV("%s: converting to format %c%c%c%c", __FUNCTION__, outputFourcc & 0xFF,
                          (outputFourcc >> 8) & 0xFF, (outputFourcc >> 16) & 0xFF,
                          (outputFourcc >> 24) & 0xFF);
                    sHandleImporter.unlock(*(halBuf.bufPtr));

                    ImageBuffer dst{};
                    dst.fd = (*halBuf.bufPtr)->data[0];
                    dst.format = outputFourcc;
                    dst.width = halBuf.width;
                    dst.height = halBuf.height;
#if ANDROID_VERSION >= 15
                    dst.wstride = outLayout.ystride;
#else
                    dst.wstride = outLayout.yStride;
#endif
                    dst.hstride = halBuf.height;

                    auto src = dst;
                    src.format = req->frameIn->mFourcc;
                    auto it =
                            std::find_if(session->mGraphBuffers.begin(),
                                         session->mGraphBuffers.end(), [&](const auto& b) -> bool {
                                             return (uint64_t)b.get() == idx;
                                         });
                    if (it != session->mGraphBuffers.end()) {
                        src.fd =
                                reinterpret_cast<GrallocFrameBuffer*>(it->get())->plane()->fd.Get();
                        src.format = it->get()->fourcc();
                        src.width = it->get()->width();
                        src.height = it->get()->height();
                        src.wstride = it->get()->stride();
                        src.hstride = it->get()->height();
                    } else {
                        lk.unlock();
                        return onDeviceError("%s: invalid rvcam buffer index %llu!", __FUNCTION__,
                                             idx);
                    }

                    int relFence = -1;
                    ImageBuffer pat{};
                    int usage = 0;
                    auto opt = ImageOperator<RgaImageOperator>();
                    if (OK !=
                        opt.process(src, dst, pat, srcRect, {}, {}, 0, &relFence,
                                    usage | transform)) {
                        lk.unlock();
                        return onDeviceError("%s: scale or crop failed!", __FUNCTION__);
                    }

                    if (relFence >= 0) {
                        halBuf.acquireFence = relFence;
                    } else {
                        lk.unlock();
                        return onDeviceError("%s: get release_fence_fd failed!", __FUNCTION__);
                    }
                } break;
                default:
                    lk.unlock();
                    return onDeviceError("%s: unknown output format %x", __FUNCTION__,
                                         halBuf.format);
            }
        }
    }  // for each buffer
    CAMERA_ATRACE_END();
    mScaledNv12Frames.clear();

    // Don't hold the lock while calling back to parent
    lk.unlock();
    Status st = parent->processCaptureResult(req);
    if (st != Status::OK) {
        return onDeviceError("%s: failed to process capture result!", __FUNCTION__);
    }
    signalRequestDone();
    return true;
}

// End AutomotiveCameraDeviceSession::OutputThread functions

void AutomotiveCameraDeviceSession::rvcamCallbackImpl(int stream_id, rvcam_event_t event_id,
                                                      rvcam_event_payload_t* p_payload) {
    uint64_t idx = p_payload->uint_payload;
    ALOGV("stream %d handle event id %d payload %" PRIu64, stream_id, static_cast<int>(event_id),
          idx);

    if (!mV4l2Streaming) {
        ALOGE("stream %d is not streaming!", stream_id);
        return;
    }

    {
        std::lock_guard<std::mutex> lk(mRvcamBufferLock);
        mRvcamBufferIndexes.push_back(idx);
    }
    mRvcamBufferReadyCond.notify_one();
}

}  // namespace implementation
}  // namespace device
}  // namespace camera
}  // namespace hardware
}  // namespace android
