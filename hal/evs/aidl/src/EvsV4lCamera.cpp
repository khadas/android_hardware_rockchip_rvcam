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

#include "EvsV4lCamera.h"

#include "EvsEnumerator.h"
#include "bufferCopyRga.h"

#include <aidl/android/hardware/graphics/common/HardwareBufferDescription.h>
#include <aidlcommonsupport/NativeHandle.h>
#include <android-base/logging.h>
#include <android-base/unique_fd.h>
#include <android/hardware_buffer.h>
#include <rvcam/base/error.h>
#include <rvcam/base/log.h>
#include <rvcam/buf/dma_buffer.h>
#include <rvcam/rvcam_api.h>
#include <ui/GraphicBufferAllocator.h>
#include <ui/GraphicBufferMapper.h>
#include <utils/SystemClock.h>

#include <sys/stat.h>
#include <sys/types.h>

using aidl::android::hardware::automotive::evs::implementation::EvsV4lCamera;
using rockchip::rvcam::DmaBuffer;
using rockchip::rvcam::FourccFormat;

namespace {

using ::aidl::android::hardware::graphics::common::BufferUsage;
using ::aidl::android::hardware::graphics::common::HardwareBufferDescription;
using ::android::base::Error;
using ::android::base::Result;
using ::ndk::ScopedAStatus;

// Arbitrary limit on number of graphics buffers allowed to be allocated
// Safeguards against unreasonable resource consumption and provides a testable limit
constexpr unsigned kMaxBuffersInFlight = 100;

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

void RvcamPollThread(void* context) {
    assert(context != nullptr);
    rvcam_frame_info_t info{};
    EvsV4lCamera* cam = reinterpret_cast<EvsV4lCamera*>(context);

    while (cam->mPollThreadRunning) {
        uint64_t idx = -1;
        int ret = 0;
        uint64_t timeout = 100;
        rvcam_get_frame(cam->mRvcamContext, &info, timeout, 0);
        if (ret != OK || info.idx == 0) {
            LOG(ERROR) << "RVCAM wait buf ready timeout!";
            continue;
        }
        idx = info.idx;

        auto it = std::find_if(cam->mGraphBuffers.begin(), cam->mGraphBuffers.end(),
                               [&](const auto& b) -> bool { return (uint64_t)b.get() == idx; });
        if (it != cam->mGraphBuffers.end()) {
            auto buf = *it;
            void* addr = buf->Map();
            if (addr) {
                LOG(ERROR) << "forward frame " << idx << " : " << addr;
                cam->forwardFrame(idx, addr);
                buf->UnMap();
            }
        } else {
            LOG(ERROR) << "find buf corresponding to the cookie " << idx << " failed!";
            break;
        }

        ret = rvcam_release_frame(cam->mRvcamContext, idx);
        if (ret != OK) {
            LOG(ERROR) << "stream " << cam->getDesc().id << " rel frame idx " << idx << " failed "
                       << ret;
            break;
        }
    }
}

#if 0
void RvcamEventCallback(rvcam_hndl_t hndl, rvcam_hndl_t ctx, rvcam_event_t event_id,
                        rvcam_event_payload_t* p_payload) {
    (void)hndl;
    (void)ctx;
    (void)event_id;
    (void)p_payload;
    ::rockchip::rvcam::HidlClient* client = reinterpret_cast<::rockchip::rvcam::HidlClient*>(hndl);
    int stream_id = client->GetStreamId();
    EvsV4lCamera* cam = reinterpret_cast<EvsV4lCamera*>(ctx);
    if (!cam) {
        LOG_ERROR("rvcam_hidl", "stream id %d has no camera pointer, something goes wrong",
                  stream_id);
        return;
    } else {
        cam->rvcamCallbackImpl(stream_id, event_id, p_payload);
    }
}
#endif

}  // namespace

namespace aidl::android::hardware::automotive::evs::implementation {

EvsV4lCamera::EvsV4lCamera(const char* deviceName,
                           std::unique_ptr<ConfigManager::CameraInfo>& camInfo) :
      mFramesAllowed(0), mFramesInUse(0), mCameraInfo(camInfo) {
    LOG(DEBUG) << "EvsV4lCamera instantiated";

    mDescription.id = deviceName;
    if (camInfo) {
        uint8_t* ptr = reinterpret_cast<uint8_t*>(camInfo->characteristics);
        const size_t len = get_camera_metadata_size(camInfo->characteristics);
        mDescription.metadata.insert(mDescription.metadata.end(), ptr, ptr + len);
    }

    // Default output buffer format.
    mFormat = HAL_PIXEL_FORMAT_RGBA_8888;

    // How we expect to use the gralloc buffers we'll exchange with our client
    mUsage = GRALLOC_USAGE_HW_TEXTURE | GRALLOC_USAGE_SW_READ_RARELY | GRALLOC_USAGE_SW_WRITE_OFTEN;
}

EvsV4lCamera::~EvsV4lCamera() {
    LOG(DEBUG) << "EvsV4lCamera being destroyed";
    shutdown();
}

// This gets called if another caller "steals" ownership of the camera
void EvsV4lCamera::shutdown() {
    LOG(DEBUG) << "EvsV4lCamera shutdown";

    if (!mRvcamContext) {
        LOG(WARNING) << "Ignoring this call when camera has been lost.";
        return;
    }

    // Make sure our output stream is cleaned up
    // (It really should be already)
    stopVideoStream();

    // Note:  Since stopVideoStream is blocking, no other threads can now be running

    std::unique_lock<std::mutex> lock(mAccessLock);
    // Close our video capture device
    int ret = rvcam_close(mRvcamContext);
    if (ret != OK) {
        LOG(ERROR) << "rvcam_close() failed";
    }

    mRvcamContext = nullptr;

    // Drop all the graphics buffers we've been using
    if (mBuffers.size() > 0) {
        ::android::GraphicBufferAllocator& alloc(::android::GraphicBufferAllocator::get());
        for (auto&& rec : mBuffers) {
            if (rec.inUse) LOG(WARNING) << "Releasing buffer despite remote ownership";
            if (rec.handle) {
                alloc.free(rec.handle);
                rec.handle = nullptr;
            }
        }
        mBuffers.clear();
    }
}

void EvsV4lCamera::rvcamCallbackImpl(int stream_id, rvcam_event_t event_id,
                                     rvcam_event_payload_t* p_payload) {
    uint64_t idx = p_payload->uint_payload;
    rvcam_frame_info_t info{};
    info.release_fence = -1;
    info.idx = p_payload->uint_payload;

    LOG(VERBOSE) << "stream " << stream_id << " handle event id " << event_id << " payload "
               << p_payload->uint_payload << " idx " << idx;

    auto ret = rvcam_get_frame(mRvcamContext, &info, 0, 0);
    if (ret != OK) {
        LOG(ERROR) << "stream " << stream_id << " get frame idx " << idx << " failed " << ret;
        return;
    }

    auto it = std::find_if(mGraphBuffers.begin(), mGraphBuffers.end(),
                           [&](const auto& b) -> bool { return (uint64_t)b.get() == idx; });
    if (it != mGraphBuffers.end()) {
        auto buf = *it;
        void* addr = buf->Map();
        if (addr) {
            LOG(ERROR) << "forward frame " << idx << " : " << addr;
            forwardFrame(idx, addr);
            buf->UnMap();
        }
    }

    ret = rvcam_release_frame(mRvcamContext, p_payload->uint_payload);
    if (ret != OK) {
        LOG(ERROR) << "stream " << stream_id << " rel frame idx " << idx << " failed " << ret;
    }
}

// Methods from ::aidl::android::hardware::automotive::evs::IEvsCamera follow.
ScopedAStatus EvsV4lCamera::getCameraInfo(CameraDesc* _aidl_return) {
    LOG(DEBUG) << __FUNCTION__;

    // Send back our self description
    *_aidl_return = mDescription;
    return ScopedAStatus::ok();
}

ScopedAStatus EvsV4lCamera::setMaxFramesInFlight(int32_t bufferCount) {
    LOG(DEBUG) << __FUNCTION__;
    std::lock_guard<std::mutex> lock(mAccessLock);

    // If we've been displaced by another owner of the camera, then we can't do anything else
    if (!mRvcamContext) {
        LOG(WARNING) << "Ignoring setMaxFramesInFlight call when camera has been lost.";
        return ScopedAStatus::fromServiceSpecificError(static_cast<int>(EvsResult::OWNERSHIP_LOST));
    }

    // We cannot function without at least one video buffer to send data
    if (bufferCount < 1) {
        LOG(ERROR) << "Ignoring setMaxFramesInFlight with less than one buffer requested";
        return ScopedAStatus::fromServiceSpecificError(static_cast<int>(EvsResult::INVALID_ARG));
    }

    // Update our internal state
    if (!setAvailableFrames_Locked(bufferCount)) {
        return ScopedAStatus::fromServiceSpecificError(
                static_cast<int>(EvsResult::BUFFER_NOT_AVAILABLE));
    }

    return ScopedAStatus::ok();
}

ScopedAStatus EvsV4lCamera::startVideoStream(const std::shared_ptr<IEvsCameraStream>& client) {
    LOG(DEBUG) << __FUNCTION__;
    std::lock_guard<std::mutex> lock(mAccessLock);

    // If we've been displaced by another owner of the camera, then we can't do anything else
    if (!mRvcamContext) {
        LOG(WARNING) << "Ignoring startVideoStream call when camera has been lost.";
        return ScopedAStatus::fromServiceSpecificError(static_cast<int>(EvsResult::OWNERSHIP_LOST));
    }

    if (mStream) {
        LOG(ERROR) << "Ignoring startVideoStream call when a stream is already running.";
        return ScopedAStatus::fromServiceSpecificError(
                static_cast<int>(EvsResult::STREAM_ALREADY_RUNNING));
    }

    // If the client never indicated otherwise, configure ourselves for a single streaming buffer
    if (mFramesAllowed < 1) {
        if (!setAvailableFrames_Locked(3)) {
            LOG(ERROR) << "Failed to start stream because we couldn't get a graphics buffer";
            return ScopedAStatus::fromServiceSpecificError(
                    static_cast<int>(EvsResult::BUFFER_NOT_AVAILABLE));
        }
    }

    if (!allocRvcamInternalBuffers(3)) {
        return ScopedAStatus::fromServiceSpecificError(
                static_cast<int>(EvsResult::BUFFER_NOT_AVAILABLE));
    }

    auto ret = rvcam_s_buffers(mRvcamContext, &mRvcamBuffers);
    if (OK != ret) {
        LOG(ERROR) << "rvcam_s_buffers failed with error %d" << ret;
        return ScopedAStatus::fromServiceSpecificError(
                static_cast<int>(EvsResult::BUFFER_NOT_AVAILABLE));
    }

    // Choose which image transfer function we need
    // Map from V4L2 to Android graphic buffer format
    const uint32_t videoSrcFormat = RvcamFormatToFourCC(mRvcamFrameFormat);
    LOG(INFO) << "Configuring to accept " << *(reinterpret_cast<const char*>(&videoSrcFormat))
              << *(reinterpret_cast<const char*>(&videoSrcFormat) + 1)
              << *(reinterpret_cast<const char*>(&videoSrcFormat) + 2)
              << *(reinterpret_cast<const char*>(&videoSrcFormat) + 3)
              << " camera data and convert to " << std::hex << mFormat;

    switch (mFormat) {
        case HAL_PIXEL_FORMAT_YCRCB_420_SP:
            switch (videoSrcFormat) {
                case V4L2_PIX_FMT_NV21:
                    mFillBufferFromVideo = fillNV21FromNV21Rga;
                    break;
                case V4L2_PIX_FMT_YUYV:
                    mFillBufferFromVideo = fillNV21FromYUYVRga;
                    break;
                default:
                    LOG(ERROR) << "Unhandled camera output format: "
                               << *(reinterpret_cast<const char*>(&videoSrcFormat))
                               << *(reinterpret_cast<const char*>(&videoSrcFormat) + 1)
                               << *(reinterpret_cast<const char*>(&videoSrcFormat) + 2)
                               << *(reinterpret_cast<const char*>(&videoSrcFormat) + 3) << std::hex
                               << videoSrcFormat;
            }
            break;
        case HAL_PIXEL_FORMAT_RGBA_8888:
            switch (videoSrcFormat) {
                case V4L2_PIX_FMT_YUYV:
                    mFillBufferFromVideo = fillRGBAFromYUYVRga;
                    break;
                case V4L2_PIX_FMT_NV12:
                    mFillBufferFromVideo = fillRGBAFromNV12Rga;
                    break;
                case V4L2_PIX_FMT_NV21:
                    mFillBufferFromVideo = fillRGBAFromNV21Rga;
                    break;
                case V4L2_PIX_FMT_NV16:
                    mFillBufferFromVideo = fillRGBAFromNV16Rga;
                    break;
                case V4L2_PIX_FMT_NV61:
                    mFillBufferFromVideo = fillRGBAFromNV61Rga;
                    break;
                default:
                    LOG(ERROR) << "Unhandled camera source format " << (char*)&videoSrcFormat;
            }
            break;
        case HAL_PIXEL_FORMAT_YCBCR_422_I:
            switch (videoSrcFormat) {
                case V4L2_PIX_FMT_YUYV:
                    mFillBufferFromVideo = fillYUYVFromYUYVRga;
                    break;
                case V4L2_PIX_FMT_UYVY:
                    mFillBufferFromVideo = fillYUYVFromUYVYRga;
                    break;
                default:
                    LOG(ERROR) << "Unhandled camera source format " << (char*)&videoSrcFormat;
            }
            break;
        default:
            LOG(ERROR) << "Unhandled camera format " << (char*)&mFormat;
    }

    // Record the user's callback for use when we have a frame ready
    mStream = client;

#if 0
    rvcam_param_value_t param_value;
    rvcam_stream_event_cb_info_t info;
    info.cb = static_cast<rvcam_stream_event_cb_t>(RvcamEventCallback);
    info.ctx = static_cast<rvcam_hndl_t>(this);
    param_value.ptr_value = reinterpret_cast<void*>(&info);
    ret = rvcam_s_param(mRvcamContext, RVCAM_PARAM_EVENT_CB, &param_value);
    if (ret != OK) {
        // No need to hold onto this if we failed to start
        mStream = nullptr;
        LOG(ERROR) << "rvcam_s_param failed";
        return ScopedAStatus::fromServiceSpecificError(
                static_cast<int>(EvsResult::UNDERLYING_SERVICE_ERROR));
    }
#endif
    mPollThreadRunning = true;
    mPollThread = std::thread(RvcamPollThread, this);

    ret = rvcam_start(mRvcamContext);
    if (ret != OK) {
        // No need to hold onto this if we failed to start
        mStream = nullptr;
        LOG(ERROR) << "rvcam_start failed";
        return ScopedAStatus::fromServiceSpecificError(
                static_cast<int>(EvsResult::UNDERLYING_SERVICE_ERROR));
    }

    return ScopedAStatus::ok();
}

ScopedAStatus EvsV4lCamera::stopVideoStream() {
    LOG(DEBUG) << __FUNCTION__;

    // Tell the capture device to stop (and block until it does)
    if (!mRvcamContext) {
        LOG(ERROR) << "Ignoring stopVideoStream call when camera has been lost.";
        return ScopedAStatus::fromServiceSpecificError(static_cast<int>(EvsResult::OWNERSHIP_LOST));
    }

    mPollThreadRunning = false;
    if (mPollThread.joinable()) {
        mPollThread.join();
    }

    int ret = rvcam_stop(mRvcamContext);
    if (ret != OK) {
        LOG(ERROR) << "rvcam_stop() failed";
    }

    if (mStream) {
        std::unique_lock<std::mutex> lock(mAccessLock);

        EvsEventDesc event;
        event.aType = EvsEventType::STREAM_STOPPED;
        auto result = mStream->notify(event);
        if (!result.isOk()) {
            LOG(WARNING) << "Error delivering end of stream event";
        }

        // Drop our reference to the client's stream receiver
        mStream = nullptr;
    }

    if (mRvcamBuffers.buffers) {
        free(mRvcamBuffers.buffers);
        mRvcamBuffers.buffers = nullptr;
    }
    mGraphBuffers.clear();

    return ScopedAStatus::ok();
}

ScopedAStatus EvsV4lCamera::getPhysicalCameraInfo([[maybe_unused]] const std::string& id,
                                                  CameraDesc* _aidl_return) {
    LOG(DEBUG) << __FUNCTION__;

    // This method works exactly same as getCameraInfo_1_1() in EVS HW module.
    *_aidl_return = mDescription;
    return ScopedAStatus::ok();
}

ScopedAStatus EvsV4lCamera::doneWithFrame(const std::vector<BufferDesc>& buffers) {
    LOG(DEBUG) << __FUNCTION__;

    for (const auto& buffer : buffers) {
        doneWithFrame_impl(buffer);
    }

    return ScopedAStatus::ok();
}

ScopedAStatus EvsV4lCamera::pauseVideoStream() {
    return ScopedAStatus::fromServiceSpecificError(static_cast<int>(EvsResult::NOT_SUPPORTED));
}

ScopedAStatus EvsV4lCamera::resumeVideoStream() {
    return ScopedAStatus::fromServiceSpecificError(static_cast<int>(EvsResult::NOT_SUPPORTED));
}

ScopedAStatus EvsV4lCamera::setPrimaryClient() {
    /* Because EVS HW module reference implementation expects a single client at
     * a time, this returns a success code always.
     */
    return ScopedAStatus::ok();
}

ScopedAStatus EvsV4lCamera::forcePrimaryClient(const std::shared_ptr<IEvsDisplay>&) {
    /* Because EVS HW module reference implementation expects a single client at
     * a time, this returns a success code always.
     */
    return ScopedAStatus::ok();
}

ScopedAStatus EvsV4lCamera::unsetPrimaryClient() {
    /* Because EVS HW module reference implementation expects a single client at
     * a time, there is no chance that this is called by the secondary client and
     * therefore returns a success code always.
     */
    return ScopedAStatus::ok();
}

ScopedAStatus EvsV4lCamera::getParameterList(std::vector<CameraParam>* _aidl_return) {
    if (mCameraInfo) {
        _aidl_return->resize(mCameraInfo->controls.size());
        auto idx = 0;
        for (auto& [name, range] : mCameraInfo->controls) {
            (*_aidl_return)[idx++] = name;
        }
    }

    return ScopedAStatus::ok();
}

ScopedAStatus EvsV4lCamera::getIntParameterRange(CameraParam id, ParameterRange* _aidl_return) {
    if (!mCameraInfo) {
        return ScopedAStatus::fromServiceSpecificError(static_cast<int>(EvsResult::NOT_SUPPORTED));
    }

    auto it = mCameraInfo->controls.find(id);
    if (it == mCameraInfo->controls.end()) {
        return ScopedAStatus::fromServiceSpecificError(static_cast<int>(EvsResult::NOT_SUPPORTED));
    }

    _aidl_return->min = std::get<0>(it->second);
    _aidl_return->max = std::get<1>(it->second);
    _aidl_return->step = std::get<2>(it->second);

    return ScopedAStatus::ok();
}

ScopedAStatus EvsV4lCamera::setIntParameter(CameraParam id, int32_t value,
                                            std::vector<int32_t>* effectiveValue) {
    (void)id;
    (void)value;
    (*effectiveValue)[0] = 0;
    return ScopedAStatus::fromServiceSpecificError(
            static_cast<int>(EvsResult::UNDERLYING_SERVICE_ERROR));
}

ScopedAStatus EvsV4lCamera::getIntParameter(CameraParam id, std::vector<int32_t>* value) {
    (void)id;
    (*value)[0] = 0;
    return ScopedAStatus::fromServiceSpecificError(
            static_cast<int>(EvsResult::INVALID_ARG));
}

ScopedAStatus EvsV4lCamera::setExtendedInfo(int32_t opaqueIdentifier,
                                            const std::vector<uint8_t>& opaqueValue) {
    mExtInfo.insert_or_assign(opaqueIdentifier, opaqueValue);
    return ScopedAStatus::ok();
}

ScopedAStatus EvsV4lCamera::getExtendedInfo(int32_t opaqueIdentifier,
                                            std::vector<uint8_t>* opaqueValue) {
    const auto it = mExtInfo.find(opaqueIdentifier);
    if (it == mExtInfo.end()) {
        return ScopedAStatus::fromServiceSpecificError(static_cast<int>(EvsResult::INVALID_ARG));
    } else {
        *opaqueValue = mExtInfo[opaqueIdentifier];
    }

    return ScopedAStatus::ok();
}

ScopedAStatus EvsV4lCamera::importExternalBuffers(const std::vector<BufferDesc>& buffers,
                                                  int32_t* _aidl_return) {
    LOG(DEBUG) << __FUNCTION__;

    // If we've been displaced by another owner of the camera, then we can't do anything else
    if (!mRvcamContext) {
        LOG(WARNING) << "Ignoring a request add external buffers "
                     << "when camera has been lost.";
        *_aidl_return = 0;
        return ScopedAStatus::fromServiceSpecificError(static_cast<int>(EvsResult::OWNERSHIP_LOST));
    }

    size_t numBuffersToAdd = buffers.size();
    if (numBuffersToAdd < 1) {
        LOG(DEBUG) << "No buffers to add.";
        *_aidl_return = 0;
        return ScopedAStatus::ok();
    }

    {
        std::lock_guard<std::mutex> lock(mAccessLock);
        if (numBuffersToAdd > (kMaxBuffersInFlight - mFramesAllowed)) {
            numBuffersToAdd -= (kMaxBuffersInFlight - mFramesAllowed);
            LOG(WARNING) << "Exceed the limit on number of buffers.  " << numBuffersToAdd
                         << " buffers will be added only.";
        }

        ::android::GraphicBufferMapper& mapper = ::android::GraphicBufferMapper::get();
        const auto before = mFramesAllowed;
        for (size_t i = 0; i < numBuffersToAdd; ++i) {
            // TODO: reject if external buffer is configured differently.
            auto& b = buffers[i];
            const HardwareBufferDescription& description = b.buffer.description;

            // Import a buffer to add
            buffer_handle_t memHandle = nullptr;
            const auto result =
                    mapper.importBuffer(::android::dupFromAidl(b.buffer.handle), description.width,
                                        description.height, 1,
                                        static_cast<::android::PixelFormat>(description.format),
                                        static_cast<uint64_t>(description.usage),
                                        description.stride, &memHandle);
            if (result != ::android::NO_ERROR || memHandle == nullptr) {
                LOG(WARNING) << "Failed to import a buffer " << b.bufferId;
                continue;
            }

            auto stored = false;
            for (auto&& rec : mBuffers) {
                if (rec.handle == nullptr) {
                    // Use this existing entry
                    rec.handle = memHandle;
                    rec.inUse = false;

                    stored = true;
                    break;
                }
            }

            if (!stored) {
                // Add a BufferRecord wrapping this handle to our set of available buffers
                mBuffers.push_back(std::move(BufferRecord(memHandle)));
            }

            ++mFramesAllowed;
        }

        if (!allocRvcamInternalBuffers(3)) {
            *_aidl_return = 0;
            return ScopedAStatus::fromServiceSpecificError(static_cast<int>(EvsResult::UNDERLYING_SERVICE_ERROR));
        }

        auto ret = rvcam_s_buffers(mRvcamContext, &mRvcamBuffers);
        if (OK != ret) {
            LOG(ERROR) << "rvcam_s_buffers failed with error %d" << ret;
            *_aidl_return = 0;
            return ScopedAStatus::fromServiceSpecificError(static_cast<int>(EvsResult::UNDERLYING_SERVICE_ERROR));
        }

        *_aidl_return = mFramesAllowed - before;
        return ScopedAStatus::ok();
    }
}

EvsResult EvsV4lCamera::doneWithFrame_impl(const BufferDesc& bufferDesc) {
    if (!mRvcamContext) {
        LOG(WARNING) << "Ignoring doneWithFrame call when camera has been lost.";
        return EvsResult::OK;
    }

    if (static_cast<uint32_t>(bufferDesc.bufferId) >= mBuffers.size()) {
        LOG(WARNING) << "Ignoring doneWithFrame called with invalid id " << bufferDesc.bufferId
                     << " (max is " << mBuffers.size() - 1 << ")";
        return EvsResult::OK;
    }

    // Mark this buffer as available
    {
        std::lock_guard<std::mutex> lock(mAccessLock);
        mBuffers[bufferDesc.bufferId].inUse = false;
        --mFramesInUse;

        // If this frame's index is high in the array, try to move it down
        // to improve locality after mFramesAllowed has been reduced.
        if (static_cast<uint32_t>(bufferDesc.bufferId) >= mFramesAllowed) {
            // Find an empty slot lower in the array (which should always exist in this case)
            bool found = false;
            for (auto&& rec : mBuffers) {
                if (!rec.handle) {
                    rec.handle = mBuffers[bufferDesc.bufferId].handle;
                    mBuffers[bufferDesc.bufferId].handle = nullptr;
                    found = true;
                    break;
                }
            }

            if (!found) {
                LOG(WARNING) << "No empty slot!";
            }
        }
    }

    return EvsResult::OK;
}

EvsResult EvsV4lCamera::doneWithFrame_impl(uint32_t bufferId, buffer_handle_t handle) {
    std::lock_guard<std::mutex> lock(mAccessLock);

    // If we've been displaced by another owner of the camera, then we can't do anything else
    if (!mRvcamContext) {
        LOG(WARNING) << "Ignoring doneWithFrame call when camera has been lost.";
        return EvsResult::OK;
    }

    if (handle == nullptr) {
        LOG(ERROR) << "Ignoring doneWithFrame called with null handle";
    } else if (bufferId >= mBuffers.size()) {
        LOG(ERROR) << "Ignoring doneWithFrame called with invalid bufferId " << bufferId
                   << " (max is " << mBuffers.size() - 1 << ")";
    } else if (!mBuffers[bufferId].inUse) {
        LOG(ERROR) << "Ignoring doneWithFrame called on frame " << bufferId
                   << " which is already free";
    } else {
        // Mark the frame as available
        mBuffers[bufferId].inUse = false;
        --mFramesInUse;

        // If this frame's index is high in the array, try to move it down
        // to improve locality after mFramesAllowed has been reduced.
        if (bufferId >= mFramesAllowed) {
            // Find an empty slot lower in the array (which should always exist in this case)
            bool found = false;
            for (auto&& rec : mBuffers) {
                if (!rec.handle) {
                    rec.handle = mBuffers[bufferId].handle;
                    mBuffers[bufferId].handle = nullptr;
                    found = true;
                    break;
                }
            }

            if (!found) {
                LOG(WARNING) << "No empty slot!";
            }
        }
    }

    return EvsResult::OK;
}

bool EvsV4lCamera::setAvailableFrames_Locked(unsigned bufferCount) {
    if (bufferCount < 1) {
        LOG(ERROR) << "Ignoring request to set buffer count to zero";
        return false;
    }
    if (bufferCount > kMaxBuffersInFlight) {
        LOG(ERROR) << "Rejecting buffer request in excess of internal limit";
        return false;
    }

    // Is an increase required?
    if (mFramesAllowed < bufferCount) {
        // An increase is required
        auto needed = bufferCount - mFramesAllowed;
        LOG(INFO) << "Allocating " << needed << " buffers for camera frames";

        auto added = increaseAvailableFrames_Locked(needed);
        if (added != needed) {
            // If we didn't add all the frames we needed, then roll back to the previous state
            LOG(ERROR) << "Rolling back to previous frame queue size";
            decreaseAvailableFrames_Locked(added);
            return false;
        }
    } else if (mFramesAllowed > bufferCount) {
        // A decrease is required
        auto framesToRelease = mFramesAllowed - bufferCount;
        LOG(INFO) << "Returning " << framesToRelease << " camera frame buffers";

        auto released = decreaseAvailableFrames_Locked(framesToRelease);
        if (released != framesToRelease) {
            // This shouldn't happen with a properly behaving client because the client
            // should only make this call after returning sufficient outstanding buffers
            // to allow a clean resize.
            LOG(ERROR) << "Buffer queue shrink failed -- too many buffers currently in use?";
        }
    }

    return true;
}

unsigned EvsV4lCamera::increaseAvailableFrames_Locked(unsigned numToAdd) {
    // Acquire the graphics buffer allocator
    ::android::GraphicBufferAllocator& alloc(::android::GraphicBufferAllocator::get());

    unsigned added = 0;
    while (added < numToAdd) {
        unsigned pixelsPerLine = 0;
        buffer_handle_t memHandle = nullptr;
        auto result = alloc.allocate(mRvcamFrameWidth, mRvcamFrameHeight, mFormat, 1, mUsage,
                                     &memHandle, &pixelsPerLine, 0, "EvsV4lCamera");
        if (result != ::android::NO_ERROR) {
            LOG(ERROR) << "Error " << result << " allocating " << mRvcamFrameWidth << " x "
                       << mRvcamFrameHeight << " graphics buffer";
            break;
        }
        if (memHandle == nullptr) {
            LOG(ERROR) << "We didn't get a buffer handle back from the allocator";
            break;
        }
        if (mStride > 0) {
            if (mStride != pixelsPerLine) {
                LOG(ERROR) << "We did not expect to get buffers with different strides!";
            }
        } else {
            // Gralloc defines stride in terms of pixels per line
            mStride = pixelsPerLine;
        }

        // Find a place to store the new buffer
        auto stored = false;
        for (auto&& rec : mBuffers) {
            if (rec.handle == nullptr) {
                // Use this existing entry
                rec.handle = memHandle;
                rec.inUse = false;
                stored = true;
                break;
            }
        }
        if (!stored) {
            // Add a BufferRecord wrapping this handle to our set of available buffers
            mBuffers.push_back(std::move(BufferRecord(memHandle)));
        }

        ++mFramesAllowed;
        ++added;
    }

    return added;
}

unsigned EvsV4lCamera::decreaseAvailableFrames_Locked(unsigned numToRemove) {
    // Acquire the graphics buffer allocator
    ::android::GraphicBufferAllocator& alloc(::android::GraphicBufferAllocator::get());

    unsigned removed = 0;
    for (auto&& rec : mBuffers) {
        // Is this record not in use, but holding a buffer that we can free?
        if ((rec.inUse == false) && (rec.handle != nullptr)) {
            // Release buffer and update the record so we can recognize it as "empty"
            alloc.free(rec.handle);
            rec.handle = nullptr;

            --mFramesAllowed;
            ++removed;

            if (removed == numToRemove) {
                break;
            }
        }
    }

    return removed;
}

// This is the async callback from the video camera that tells us a frame is ready
void EvsV4lCamera::forwardFrame(int index, void* pData) {
    LOG(DEBUG) << __FUNCTION__;
    bool readyForFrame = false;
    unsigned idx = 0;

    // Lock scope for updating shared state
    {
        std::lock_guard<std::mutex> lock(mAccessLock);

        // Are we allowed to issue another buffer?
        if (mFramesInUse >= mFramesAllowed) {
            // Can't do anything right now -- skip this frame
            LOG(WARNING) << "Skipped a frame because too many are in flight";
        } else {
            // Identify an available buffer to fill
            for (idx = 0; idx < mBuffers.size(); idx++) {
                if (!mBuffers[idx].inUse) {
                    if (mBuffers[idx].handle != nullptr) {
                        // Found an available record, so stop looking
                        break;
                    }
                }
            }
            if (idx >= mBuffers.size()) {
                // This shouldn't happen since we already checked mFramesInUse vs mFramesAllowed
                LOG(ERROR) << "Failed to find an available buffer slot";
            } else {
                // We're going to make the frame busy
                mBuffers[idx].inUse = true;
                mFramesInUse++;
                readyForFrame = true;
            }
        }
    }

    if (mDumpFrame) {
        // Construct a target filename with the device identifier
        std::string filename = std::string(mDescription.id);
        std::replace(filename.begin(), filename.end(), '/', '_');
        filename = mDumpPath + filename + "_" + std::to_string(mFrameCounter) + ".bin";

        ::android::base::unique_fd fd(
                open(filename.data(), O_WRONLY | O_CREAT, S_IRUSR | S_IWUSR | S_IRGRP));
        LOG(ERROR) << filename << ", " << fd;
        if (fd == -1) {
            PLOG(ERROR) << "Failed to open a file, " << filename;
        } else {
            auto width = mRvcamFrameWidth;
            auto height = mRvcamFrameHeight;
            auto len = write(fd.get(), &width, sizeof(width));
            len += write(fd.get(), &height, sizeof(height));
            len += write(fd.get(), &mStride, sizeof(mStride));
            len += write(fd.get(), &mFormat, sizeof(mFormat));
            
            LOG(INFO) << len << " bytes are written to " << filename;
        }
    }

    if (!readyForFrame) {
        // We need to return the video buffer so it can capture a new frame
        // TODO(Cody) .markFrameConsumed(pV4lBuff->index);
        LOG(INFO) << "markFrameConsumed " << index;
    } else {
        using AidlPixelFormat = ::aidl::android::hardware::graphics::common::PixelFormat;

        // Assemble the buffer description we'll transmit below
        buffer_handle_t memHandle = mBuffers[idx].handle;
        BufferDesc bufferDesc = {
                .buffer =
                        {
                                .description =
                                        {
                                                .width = static_cast<int32_t>(mRvcamFrameWidth),
                                                .height = static_cast<int32_t>(mRvcamFrameHeight),
                                                .layers = 1,
                                                .format = static_cast<AidlPixelFormat>(mFormat),
                                                .usage = static_cast<BufferUsage>(mUsage),
                                                .stride = static_cast<int32_t>(mStride),
                                        },
                                .handle = ::android::dupToAidl(memHandle),
                        },
                .bufferId = static_cast<int32_t>(idx),
                .deviceId = mDescription.id,
                .timestamp = static_cast<int64_t>(::android::elapsedRealtimeNano() * 1e+3),
        };

        #if 0

        // Lock our output buffer for writing
        // TODO(b/145459970): Sometimes, physical camera device maps a buffer
        // into the address that is about to be unmapped by another device; this
        // causes SEGV_MAPPER.
        void* targetPixels = nullptr;
        ::android::GraphicBufferMapper& mapper = ::android::GraphicBufferMapper::get();
        auto result =
                mapper.lock(memHandle, GRALLOC_USAGE_SW_WRITE_OFTEN | GRALLOC_USAGE_SW_READ_NEVER,
                            ::android::Rect(bufferDesc.buffer.description.width,
                                            bufferDesc.buffer.description.height),
                            (void**)&targetPixels);

        // If we failed to lock the pixel buffer, we're about to crash, but log it first
        if (!targetPixels) {
            // TODO(b/145457727): When EvsHidlTest::CameraToDisplayRoundTrip
            // test case was repeatedly executed, EVS occasionally fails to map
            // a buffer.
            LOG(ERROR) << "Camera failed to gain access to image buffer for writing - "
                       << " status: " << ::android::statusToString(result);
        }

        // Transfer the video image into the output buffer, making any needed
        // format conversion along the way
        mFillBufferFromVideo(bufferDesc, (uint8_t*)targetPixels, pData, mStride);

        // Unlock the output buffer
        mapper.unlock(memHandle);

        // Give the video frame back to the underlying device for reuse
        // Note that we do this before making the client callback to give the
        // underlying camera more time to capture the next frame
        //mVideo.markFrameConsumed(pV4lBuff->index);
    #else
        mFillBufferFromVideo(bufferDesc, (uint8_t*)nullptr, pData, mStride);
    #endif

        // Issue the (asynchronous) callback to the client -- can't be holding
        // the lock
        auto flag = false;
        if (mStream) {
            std::vector<BufferDesc> frames;
            frames.push_back(std::move(bufferDesc));
            flag = mStream->deliverFrame(frames).isOk();
        }

        if (flag) {
            LOG(DEBUG) << "Delivered " << memHandle << " as id " << bufferDesc.bufferId;
        } else {
            // This can happen if the client dies and is likely unrecoverable.
            // To avoid consuming resources generating failing calls, we stop sending
            // frames.  Note, however, that the stream remains in the "STREAMING" state
            // until cleaned up on the main thread.
            LOG(ERROR) << "Frame delivery call failed in the transport layer.";

            // Since we didn't actually deliver it, mark the frame as available
            std::lock_guard<std::mutex> lock(mAccessLock);
            mBuffers[idx].inUse = false;
            --mFramesInUse;
        }
    }

    // Increse a frame counter
    ++mFrameCounter;
}

bool EvsV4lCamera::convertToV4l2CID(CameraParam id, uint32_t& v4l2cid) {
    switch (id) {
        case CameraParam::BRIGHTNESS:
            v4l2cid = V4L2_CID_BRIGHTNESS;
            break;
        case CameraParam::CONTRAST:
            v4l2cid = V4L2_CID_CONTRAST;
            break;
        case CameraParam::AUTO_WHITE_BALANCE:
            v4l2cid = V4L2_CID_AUTO_WHITE_BALANCE;
            break;
        case CameraParam::WHITE_BALANCE_TEMPERATURE:
            v4l2cid = V4L2_CID_WHITE_BALANCE_TEMPERATURE;
            break;
        case CameraParam::SHARPNESS:
            v4l2cid = V4L2_CID_SHARPNESS;
            break;
        case CameraParam::AUTO_EXPOSURE:
            v4l2cid = V4L2_CID_EXPOSURE_AUTO;
            break;
        case CameraParam::ABSOLUTE_EXPOSURE:
            v4l2cid = V4L2_CID_EXPOSURE_ABSOLUTE;
            break;
        case CameraParam::AUTO_FOCUS:
            v4l2cid = V4L2_CID_FOCUS_AUTO;
            break;
        case CameraParam::ABSOLUTE_FOCUS:
            v4l2cid = V4L2_CID_FOCUS_ABSOLUTE;
            break;
        case CameraParam::ABSOLUTE_ZOOM:
            v4l2cid = V4L2_CID_ZOOM_ABSOLUTE;
            break;
        default:
            LOG(ERROR) << "Camera parameter " << static_cast<unsigned>(id) << " is unknown.";
            return false;
    }

    return mCameraControls.find(v4l2cid) != mCameraControls.end();
}

std::shared_ptr<EvsV4lCamera> EvsV4lCamera::Create(const char* deviceName) {
    std::unique_ptr<ConfigManager::CameraInfo> nullCamInfo = nullptr;
    return Create(deviceName, nullCamInfo);
}

std::shared_ptr<EvsV4lCamera> EvsV4lCamera::Create(
        const char* deviceName,
        std::unique_ptr<ConfigManager::CameraInfo>& camInfo,
        const Stream* requestedStreamCfg) {
    (void)requestedStreamCfg;
    LOG(INFO) << "Create " << deviceName;
    std::shared_ptr<EvsV4lCamera> evsCamera =
            ndk::SharedRefBase::make<EvsV4lCamera>(deviceName, camInfo);
    if (!evsCamera) {
        return nullptr;
    }

    int cam_id = 0;
    sscanf(deviceName, "%d", &cam_id);

    evsCamera->mRvcamContext = rvcam_open(cam_id);
    if (evsCamera->mRvcamContext == nullptr) {
        LOG(ERROR) << "Failed call rvcam_open";
        return nullptr;
    }

    rvcam_param_value_t param_value;
    int ret = 0;
    ret = rvcam_g_param(evsCamera->mRvcamContext, RVCAM_PARAM_RESOLUTION, &param_value);
    if (ret != OK) {
        LOG(ERROR) << "Failed to get resolution";
        return nullptr;
    }
    evsCamera->mRvcamFrameWidth = param_value.res_value.width;
    evsCamera->mRvcamFrameHeight = param_value.res_value.height;

    ret = rvcam_g_param(evsCamera->mRvcamContext, RVCAM_PARAM_COLOR_FMT, &param_value);
    if (ret != OK) {
        LOG(ERROR) << "Failed to get color format";
        return nullptr;
    }
    evsCamera->mRvcamFrameFormat = param_value.color_value;

    param_value.buf_mode = RVCAM_BUFFER_MODE_EXTERNAL;
    ret = rvcam_s_param(evsCamera->mRvcamContext, RVCAM_PARAM_BUFFER_MODE, &param_value);
    if (ret != OK) {
        LOG(ERROR) << "rvcam_s_param buffer mode failed";
    }

    // List available camera parameters
    // TODO(Cody)

    // Please note that the buffer usage flag does not come from a given stream
    // configuration.
    evsCamera->mUsage =
            GRALLOC_USAGE_HW_TEXTURE | GRALLOC_USAGE_SW_READ_RARELY | GRALLOC_USAGE_SW_WRITE_OFTEN;

    return evsCamera;
}

using ::android::base::Result;
using ::android::base::Error;
Result<void> EvsV4lCamera::startDumpFrames(const std::string& path) {
    struct stat info;
    if (stat(path.data(), &info) != 0) {
        return Error(::android::BAD_VALUE) << "Cannot access " << path;
    } else if (!(info.st_mode & S_IFDIR)) {
        return Error(::android::BAD_VALUE) << path << " is not a directory";
    }

    mDumpPath = path;
    mDumpFrame = true;

    return {};
}

Result<void> EvsV4lCamera::stopDumpFrames() {
    if (!mDumpFrame) {
        return Error(::android::INVALID_OPERATION) << "Device is not dumping frames";
    }

    mDumpFrame = false;
    return {};
}

bool EvsV4lCamera::allocRvcamInternalBuffers(uint32_t count) {
    FrameBufferInfo info = {
            .owner = FrameBufferOwner::kGralloc,
            .width = mRvcamFrameWidth,
            .height = mRvcamFrameHeight,
            .format = RvcamFormatToFourCC(mRvcamFrameFormat),
            .flags = (uint64_t)FrameBufferUsage::kHwCameraWrite |
                    (uint64_t)FrameBufferUsage::kPrivate3 |
                    (uint64_t)FrameBufferUsage::kSwWriteOften |
                    (uint64_t)FrameBufferUsage::kSwReadOften |
                    (uint64_t)FrameBufferUsage::kPrivate3,
    };

    mGraphBuffers.clear();

    for (int i = 0; i < static_cast<int>(count); i++) {
        FrameBuffer* b = nullptr;
        auto ret = mGraphAllocator.Allocate(info, &b);
        if (ret != OK || b == nullptr) {
            LOG(INFO) << "Failed to allocate buffer, retrying without kPrivate3 flag";
            info.flags &= ~(uint64_t)FrameBufferUsage::kPrivate3;
            ret = mGraphAllocator.Allocate(info, &b);
            if (ret != OK || b == nullptr) {
                ALOGE("Failed to allocate buffer again");
                mGraphBuffers.clear();
                return false;
            }
        }
        mGraphBuffers.push_back(std::move(std::shared_ptr<FrameBuffer>(b)));
    }

    if (mRvcamBuffers.buffers) {
        free(mRvcamBuffers.buffers);
        mRvcamBuffers.buffers = NULL;
    }

    memset(&mRvcamBuffers, 0, sizeof(mRvcamBuffers));
    mRvcamBuffers.color_fmt = mRvcamFrameFormat;
    mRvcamBuffers.n_buffers = mGraphBuffers.size();
    mRvcamBuffers.buffers =
            reinterpret_cast<rvcam_buffer_t*>(calloc(sizeof(rvcam_buffer_t), count));
    if (nullptr == mRvcamBuffers.buffers) {
        LOG(ERROR) << "Failed to allocate buffer";
        mGraphBuffers.clear();
        return false;
    }

    for (int i = 0; i < static_cast<int>(mGraphBuffers.size()); i++) {
        uint64_t cookies = (uint64_t)mGraphBuffers[i].get();
        mRvcamBuffers.buffers[i].n_planes = 1;
        mRvcamBuffers.buffers[i].cookies = cookies;
        for (int j = 0; j < RVCAM_MAX_NUM_PLANES; j++) {
            mRvcamBuffers.buffers[i].planes[j] = {mRvcamFrameWidth,
                                                  mRvcamFrameHeight,
                                                  mRvcamFrameWidth,
                                                  mRvcamFrameWidth * mRvcamFrameHeight * 2,
                                                  0,
                                                  -1};
        }
        auto hndl =
                reinterpret_cast<GrallocFrameBuffer*>(mGraphBuffers[i].get())->GetNativeHandle();
        mRvcamBuffers.buffers[i].planes[0].fd = hndl->data[0];
        mRvcamBuffers.buffers[i].planes[0].size = mGraphBuffers[i]->size();
        LOG(ERROR) << "allocate buffer cookies : " << i << " : " << mRvcamBuffers.buffers[i].cookies << ", fd : " << hndl->data[0];
    }

    return true;
}

}  // namespace aidl::android::hardware::automotive::evs::implementation
