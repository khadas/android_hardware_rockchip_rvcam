/*
 * Copyright (c) 2019-2023 Rockchip Electronics Co., Ltd.
 * All Rights Reserved.
 * Confidential and Proprietary - Rockchip Electronics Co., Ltd.
 *
 * Not a contribution.
 *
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

#include "EvsV4lCamera.h"

#include "EvsEnumerator.h"
#include "bufferCopyRga.h"

#include <android-base/logging.h>
#include <android-base/unique_fd.h>
#include <android/hardware_buffer.h>
#include <rvcam/base/error.h>
#include <rvcam/base/log.h>
#include <rvcam/buf/dma_buffer.h>
#include <ui/GraphicBufferAllocator.h>
#include <ui/GraphicBufferMapper.h>
#include <utils/SystemClock.h>

#include <sys/stat.h>
#include <sys/types.h>

#include <mutex>

using android::hardware::automotive::evs::V1_1::implementation::EvsV4lCamera;
using rockchip::rvcam::DmaBuffer;
using rockchip::rvcam::FourccFormat;

namespace {

// The size of a pixel of RGBA format data in bytes
constexpr auto kBytesPerPixelRGBA = 4;

// Arbitrary limit on number of graphics buffers allowed to be allocated
// Safeguards against unreasonable resource consumption and provides a testable limit
static const unsigned MAX_BUFFERS_IN_FLIGHT = 100;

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

void RvcamEventCallback(rvcam_hndl_t hndl, rvcam_hndl_t ctx, rvcam_event_t event_id,
                        rvcam_event_payload_t* p_payload) {
    (void)hndl;
    EvsV4lCamera* cam = reinterpret_cast<EvsV4lCamera*>(ctx);
    if (!cam) {
        LOG_ERROR("rvcam_hidl", "there is no camera pointer, something goes wrong");
        return;
    } else {
        int stream_id = cam->getCameraId();
        cam->rvcamCallbackImpl(stream_id, event_id, p_payload);
    }
}

};  // anonymous namespace

namespace android {
namespace hardware {
namespace automotive {
namespace evs {
namespace V1_1 {
namespace implementation {

EvsV4lCamera::EvsV4lCamera(const char *deviceName,
                           unique_ptr<ConfigManager::CameraInfo> &camInfo) :
        mFramesAllowed(0),
        mFramesInUse(0),
        mCameraInfo(camInfo) {
    LOG(DEBUG) << "EvsV4lCamera instantiated";

    mDescription.v1.cameraId = deviceName;
    if (camInfo != nullptr) {
        mDescription.metadata.setToExternal((uint8_t *)camInfo->characteristics,
                                            get_camera_metadata_size(camInfo->characteristics));
    }

    // Default output buffer format.
    mFormat = HAL_PIXEL_FORMAT_RGBA_8888;

    // How we expect to use the gralloc buffers we'll exchange with our client
    mUsage  = GRALLOC_USAGE_HW_TEXTURE     |
              GRALLOC_USAGE_SW_READ_RARELY |
              GRALLOC_USAGE_SW_WRITE_OFTEN;
}


EvsV4lCamera::~EvsV4lCamera() {
    LOG(DEBUG) << "EvsV4lCamera being destroyed";
    shutdown();
}

//
// This gets called if another caller "steals" ownership of the camera
//
void EvsV4lCamera::shutdown()
{
    LOG(DEBUG) << "EvsV4lCamera shutdown";

    if (!mRvcamContext) {
        LOG(WARNING) << "Ignoring this call when camera has been lost.";
        return;
    }

    // Make sure our output stream is cleaned up
    // (It really should be already)
    stopVideoStream();

    // Note:  Since stopVideoStream is blocking, no other threads can now be running

    std::unique_lock <std::mutex> lock(mAccessLock);
    // Close our video capture device
    int ret = rvcam_close(mRvcamContext);
    if (ret != OK) {
        LOG(ERROR) << "rvcam_close() failed";
    }

    mRvcamContext = nullptr;

    // Drop all the graphics buffers we've been using
    if (mBuffers.size() > 0) {
        GraphicBufferAllocator& alloc(GraphicBufferAllocator::get());
        for (auto&& rec : mBuffers) {
            if (rec.inUse)
                LOG(WARNING) << "Releasing buffer despite remote ownership";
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

// Methods from ::android::hardware::automotive::evs::V1_0::IEvsCamera follow.
Return<void> EvsV4lCamera::getCameraInfo(getCameraInfo_cb _hidl_cb) {
    LOG(DEBUG) << __FUNCTION__;

    // Send back our self description
    _hidl_cb(mDescription.v1);
    return Void();
}


Return<EvsResult> EvsV4lCamera::setMaxFramesInFlight(uint32_t bufferCount) {
    LOG(DEBUG) << __FUNCTION__;
    std::lock_guard<std::mutex> lock(mAccessLock);

    // If we've been displaced by another owner of the camera, then we can't do anything else
    if (!mRvcamContext) {
        LOG(WARNING) << "Ignoring setMaxFramesInFlight call when camera has been lost.";
        return EvsResult::OWNERSHIP_LOST;
    }

    // We cannot function without at least one video buffer to send data
    if (bufferCount < 1) {
        LOG(ERROR) << "Ignoring setMaxFramesInFlight with less than one buffer requested";
        return EvsResult::INVALID_ARG;
    }

    // Update our internal state
    if (!setAvailableFrames_Locked(bufferCount)) {
        return EvsResult::BUFFER_NOT_AVAILABLE;
    }

    return EvsResult::OK;
}


Return<EvsResult> EvsV4lCamera::startVideoStream(const sp<IEvsCameraStream_1_0>& stream)  {
    LOG(DEBUG) << __FUNCTION__;
    std::unique_lock<std::mutex> lock(mAccessLock);

    // If we've been displaced by another owner of the camera, then we can't do anything else
    if (!mRvcamContext) {
        LOG(WARNING) << "Ignoring startVideoStream call when camera has been lost.";
        return EvsResult::OWNERSHIP_LOST;
    }
    if (mStream.get() != nullptr) {
        LOG(ERROR) << "Ignoring startVideoStream call when a stream is already running.";
        return EvsResult::STREAM_ALREADY_RUNNING;
    }

    // If the client never indicated otherwise, configure ourselves for a single streaming buffer
    if (mFramesAllowed < 1) {
        if (!setAvailableFrames_Locked(3)) {
            LOG(ERROR) << "Failed to start stream because we couldn't get a graphics buffer";
            return EvsResult::BUFFER_NOT_AVAILABLE;
        }
    }

    if (!allocRvcamInternalBuffers(3)) {
        return EvsResult::BUFFER_NOT_AVAILABLE;
    }

    auto ret = rvcam_s_buffers(mRvcamContext, &mRvcamBuffers);
    if (OK != ret) {
        LOG(ERROR) << "rvcam_s_buffers failed with error %d" << ret;
        return EvsResult::BUFFER_NOT_AVAILABLE;
    }

    // Choose which image transfer function we need
    // Map from V4L2 to Android graphic buffer format
    const uint32_t videoSrcFormat = RvcamFormatToFourCC(mRvcamFrameFormat);
    LOG(INFO) << "Configuring to accept "
              << *(reinterpret_cast<const char*>(&videoSrcFormat))
              << *(reinterpret_cast<const char*>(&videoSrcFormat) + 1)
              << *(reinterpret_cast<const char*>(&videoSrcFormat) + 2)
              << *(reinterpret_cast<const char*>(&videoSrcFormat) + 3)
              << " camera data and convert to " << std::hex
              << mFormat;

    switch (mFormat) {
    case HAL_PIXEL_FORMAT_YCRCB_420_SP:
        switch (videoSrcFormat) {
        case V4L2_PIX_FMT_NV21:     mFillBufferFromVideo = fillNV21FromNV21Rga;    break;
        case V4L2_PIX_FMT_YUYV:     mFillBufferFromVideo = fillNV21FromYUYVRga;    break;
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
        case V4L2_PIX_FMT_YUYV:     mFillBufferFromVideo = fillRGBAFromYUYVRga;    break;
        case V4L2_PIX_FMT_NV12:     mFillBufferFromVideo = fillRGBAFromNV12Rga;    break;
        case V4L2_PIX_FMT_NV21:     mFillBufferFromVideo = fillRGBAFromNV21Rga;    break;
        case V4L2_PIX_FMT_NV16:     mFillBufferFromVideo = fillRGBAFromNV16Rga;    break;
        case V4L2_PIX_FMT_NV61:     mFillBufferFromVideo = fillRGBAFromNV61Rga;    break;
        default:
            LOG(ERROR) << "Unhandled camera format " << (char*)&videoSrcFormat;
        }
        break;
    case HAL_PIXEL_FORMAT_YCBCR_422_I:
        switch (videoSrcFormat) {
        case V4L2_PIX_FMT_YUYV:     mFillBufferFromVideo = fillYUYVFromYUYVRga;    break;
        case V4L2_PIX_FMT_UYVY:     mFillBufferFromVideo = fillYUYVFromUYVYRga;    break;
        default:
            LOG(ERROR) << "Unhandled camera format " << (char*)&videoSrcFormat;
        }
        break;
    default:
        LOG(ERROR) << "Unhandled camera format " << (char*)&mFormat;
    }


    // Record the user's callback for use when we have a frame ready
    mStream = stream;
    mStream_1_1 = IEvsCameraStream_1_1::castFrom(mStream).withDefault(nullptr);

    rvcam_param_value_t param_value;
    rvcam_stream_event_cb_info_t info;
    info.cb = static_cast<rvcam_stream_event_cb_t>(RvcamEventCallback);
    info.ctx = static_cast<rvcam_hndl_t>(this);
    param_value.ptr_value = reinterpret_cast<void*>(&info);
    ret = rvcam_s_param(mRvcamContext, RVCAM_PARAM_EVENT_CB, &param_value);
    if (ret != OK) {
        // No need to hold onto this if we failed to start
        mStream = nullptr;
        mStream_1_1 = nullptr;
        LOG(ERROR) << "rvcam_s_param failed";
        return EvsResult::UNDERLYING_SERVICE_ERROR;
    }

    ret = rvcam_start(mRvcamContext);
    if (ret != OK) {
        // No need to hold onto this if we failed to start
        mStream = nullptr;
        mStream_1_1 = nullptr;
        LOG(ERROR) << "rvcam_start failed";
        return EvsResult::UNDERLYING_SERVICE_ERROR;
    }

    return EvsResult::OK;
}


Return<void> EvsV4lCamera::doneWithFrame(const BufferDesc_1_0& buffer)  {
    LOG(DEBUG) << __FUNCTION__;
    doneWithFrame_impl(buffer.bufferId, buffer.memHandle);

    return Void();
}


Return<void> EvsV4lCamera::stopVideoStream()  {
    LOG(DEBUG) << __FUNCTION__;

    std::unique_lock <std::mutex> lock(mAccessLock);
    // Tell the capture device to stop (and block until it does)
    if (!mRvcamContext) {
        LOG(ERROR) << "Ignoring stopVideoStream call when camera has been lost.";
        return Void();
    }

    int ret = rvcam_stop(mRvcamContext);
    if (ret != OK) {
        LOG(ERROR) << "rvcam_stop() failed";
    }

    if (mStream_1_1 != nullptr) {
        // V1.1 client is waiting on STREAM_STOPPED event.

        EvsEventDesc event;
        event.aType = EvsEventType::STREAM_STOPPED;
        auto result = mStream_1_1->notify(event);
        if (!result.isOk()) {
            LOG(ERROR) << "Error delivering end of stream event";
        }

        // Drop our reference to the client's stream receiver
        mStream_1_1 = nullptr;
        mStream     = nullptr;
    } else if (mStream != nullptr) {

        // Send one last NULL frame to signal the actual end of stream
        BufferDesc_1_0 nullBuff = {};
        auto result = mStream->deliverFrame(nullBuff);
        if (!result.isOk()) {
            LOG(ERROR) << "Error delivering end of stream marker";
        }

        // Drop our reference to the client's stream receiver
        mStream = nullptr;
    }

    if (mRvcamBuffers.buffers) {
        free(mRvcamBuffers.buffers);
        mRvcamBuffers.buffers = nullptr;
    }
    mGraphBuffers.clear();

    return Void();
}


Return<int32_t> EvsV4lCamera::getExtendedInfo(uint32_t /*opaqueIdentifier*/)  {
    LOG(DEBUG) << __FUNCTION__;
    // Return zero by default as required by the spec
    return 0;
}


Return<EvsResult> EvsV4lCamera::setExtendedInfo(uint32_t /*opaqueIdentifier*/,
                                                int32_t  /*opaqueValue*/)  {
    LOG(DEBUG) << __FUNCTION__;
    std::lock_guard<std::mutex> lock(mAccessLock);

    // If we've been displaced by another owner of the camera, then we can't do anything else
    if (!mRvcamContext) {
        LOG(WARNING) << "Ignoring setExtendedInfo call when camera has been lost.";
        return EvsResult::OWNERSHIP_LOST;
    }

    // We don't store any device specific information in this implementation
    return EvsResult::INVALID_ARG;
}


// Methods from ::android::hardware::automotive::evs::V1_1::IEvsCamera follow.
Return<void> EvsV4lCamera::getCameraInfo_1_1(getCameraInfo_1_1_cb _hidl_cb) {
    LOG(DEBUG) << __FUNCTION__;

    // Send back our self description
    _hidl_cb(mDescription);
    return Void();
}


Return<void> EvsV4lCamera::getPhysicalCameraInfo(const hidl_string& id,
                                                 getPhysicalCameraInfo_cb _hidl_cb) {
    LOG(DEBUG) << __FUNCTION__;

    // This method works exactly same as getCameraInfo_1_1() in EVS HW module.
    (void)id;
    _hidl_cb(mDescription);
    return Void();
}


Return<EvsResult> EvsV4lCamera::doneWithFrame_1_1(const hidl_vec<BufferDesc_1_1>& buffers)  {
    //LOG(DEBUG) << __FUNCTION__;

    for (auto&& buffer : buffers) {
        doneWithFrame_impl(buffer.bufferId, buffer.buffer.nativeHandle);
    }

    return EvsResult::OK;
}


Return<EvsResult> EvsV4lCamera::pauseVideoStream() {
    return EvsResult::UNDERLYING_SERVICE_ERROR;
}


Return<EvsResult> EvsV4lCamera::resumeVideoStream() {
    return EvsResult::UNDERLYING_SERVICE_ERROR;
}


Return<EvsResult> EvsV4lCamera::setMaster() {
    /* Because EVS HW module reference implementation expects a single client at
     * a time, this returns a success code always.
     */
    return EvsResult::OK;
}


Return<EvsResult> EvsV4lCamera::forceMaster(const sp<IEvsDisplay_1_0>&) {
    /* Because EVS HW module reference implementation expects a single client at
     * a time, this returns a success code always.
     */
    return EvsResult::OK;
}


Return<EvsResult> EvsV4lCamera::unsetMaster() {
    /* Because EVS HW module reference implementation expects a single client at
     * a time, there is no chance that this is called by the secondary client and
     * therefore returns a success code always.
     */
    return EvsResult::OK;
}


Return<void> EvsV4lCamera::getParameterList(getParameterList_cb _hidl_cb) {
    hidl_vec<CameraParam> hidlCtrls;
    if (mCameraInfo != nullptr) {
        hidlCtrls.resize(mCameraInfo->controls.size());
        unsigned idx = 0;
        for (auto& [cid, range]: mCameraInfo->controls) {
            hidlCtrls[idx++] = cid;
        }
    }

    _hidl_cb(hidlCtrls);
    return Void();
}


Return<void> EvsV4lCamera::getIntParameterRange(CameraParam id,
                                                getIntParameterRange_cb _hidl_cb) {
    if (mCameraInfo != nullptr) {
        auto range = mCameraInfo->controls[id];
        _hidl_cb(get<0>(range), get<1>(range), get<2>(range));
    } else {
        _hidl_cb(0, 0, 0);
    }

    return Void();
}


Return<void> EvsV4lCamera::setIntParameter(CameraParam id, int32_t value,
                                           setIntParameter_cb _hidl_cb) {
    (void)id;
    (void)value;
    hidl_vec<int32_t> values;
    values.resize(1);
    // TODO(Cody)
    _hidl_cb(EvsResult::INVALID_ARG, values);

    return Void();
}


Return<void> EvsV4lCamera::getIntParameter(CameraParam id,
                                           getIntParameter_cb _hidl_cb) {
    (void)id;
    hidl_vec<int32_t> values;
    values.resize(1);
    // TODO(Cody)
    _hidl_cb(EvsResult::INVALID_ARG, values);

    return Void();
}


Return<EvsResult> EvsV4lCamera::setExtendedInfo_1_1(uint32_t opaqueIdentifier,
                                                    const hidl_vec<uint8_t>& opaqueValue) {
    mExtInfo.insert_or_assign(opaqueIdentifier, opaqueValue);
    return EvsResult::OK;
}


Return<void> EvsV4lCamera::getExtendedInfo_1_1(uint32_t opaqueIdentifier,
                                               getExtendedInfo_1_1_cb _hidl_cb) {
    const auto it = mExtInfo.find(opaqueIdentifier);
    hidl_vec<uint8_t> value;
    auto status = EvsResult::OK;
    if (it == mExtInfo.end()) {
        status = EvsResult::INVALID_ARG;
    } else {
        value = mExtInfo[opaqueIdentifier];
    }

    _hidl_cb(status, value);
    return Void();
}


Return<void>
EvsV4lCamera::importExternalBuffers(const hidl_vec<BufferDesc_1_1>& buffers,
                                    importExternalBuffers_cb _hidl_cb) {
    LOG(DEBUG) << __FUNCTION__;

    // If we've been displaced by another owner of the camera, then we can't do anything else
    if (!mRvcamContext) {
        LOG(WARNING) << "Ignoring a request add external buffers "
                     << "when camera has been lost.";
        _hidl_cb(EvsResult::UNDERLYING_SERVICE_ERROR, mFramesAllowed);
        return {};
    }

    auto numBuffersToAdd = buffers.size();
    if (numBuffersToAdd < 1) {
        LOG(DEBUG) << "No buffers to add.";
        _hidl_cb(EvsResult::OK, mFramesAllowed);
        return {};
    }

    {
        std::scoped_lock<std::mutex> lock(mAccessLock);

        if (numBuffersToAdd > (MAX_BUFFERS_IN_FLIGHT - mFramesAllowed)) {
            numBuffersToAdd -= (MAX_BUFFERS_IN_FLIGHT - mFramesAllowed);
            LOG(WARNING) << "Exceed the limit on number of buffers.  "
                         << numBuffersToAdd << " buffers will be added only.";
        }

        GraphicBufferMapper& mapper = GraphicBufferMapper::get();
        const auto before = mFramesAllowed;
        for (auto i = 0; i < numBuffersToAdd; ++i) {
            // TODO: reject if external buffer is configured differently.
            auto& b = buffers[i];
            const AHardwareBuffer_Desc* pDesc =
                reinterpret_cast<const AHardwareBuffer_Desc *>(&b.buffer.description);

            // Import a buffer to add
            buffer_handle_t memHandle = nullptr;
            status_t result = mapper.importBuffer(b.buffer.nativeHandle,
                                                  pDesc->width,
                                                  pDesc->height,
                                                  1,
                                                  pDesc->format,
                                                  pDesc->usage,
                                                  pDesc->stride,
                                                  &memHandle);
            if (result != android::NO_ERROR || !memHandle) {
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
                mBuffers.emplace_back(memHandle);
            }

            ++mFramesAllowed;
        }

        if (!allocRvcamInternalBuffers(3)) {
            _hidl_cb(EvsResult::UNDERLYING_SERVICE_ERROR, mFramesAllowed);
            return {};
        }

        auto ret = rvcam_s_buffers(mRvcamContext, &mRvcamBuffers);
        if (OK != ret) {
            LOG(ERROR) << "rvcam_s_buffers failed with error %d" << ret;
            _hidl_cb(EvsResult::UNDERLYING_SERVICE_ERROR, mFramesAllowed);
            return {};
        }

        _hidl_cb(EvsResult::OK, mFramesAllowed - before);
        return {};
    }
}


EvsResult EvsV4lCamera::doneWithFrame_impl(const uint32_t bufferId,
                                           const buffer_handle_t memHandle) {
    std::lock_guard <std::mutex> lock(mAccessLock);

    // If we've been displaced by another owner of the camera, then we can't do anything else
    if (!mRvcamContext) {
        LOG(WARNING) << "Ignoring doneWithFrame call when camera has been lost.";
    } else {
        if (memHandle == nullptr) {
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
            mFramesInUse--;

            // If this frame's index is high in the array, try to move it down
            // to improve locality after mFramesAllowed has been reduced.
            if (bufferId >= mFramesAllowed) {
                // Find an empty slot lower in the array (which should always exist in this case)
                for (auto&& rec : mBuffers) {
                    if (rec.handle == nullptr) {
                        rec.handle = mBuffers[bufferId].handle;
                        mBuffers[bufferId].handle = nullptr;
                        break;
                    }
                }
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
    if (bufferCount > MAX_BUFFERS_IN_FLIGHT) {
        LOG(ERROR) << "Rejecting buffer request in excess of internal limit";
        return false;
    }

    // Is an increase required?
    if (mFramesAllowed < bufferCount) {
        // An increase is required
        unsigned needed = bufferCount - mFramesAllowed;
        LOG(INFO) << "Allocating " << needed << " buffers for camera frames";

        unsigned added = increaseAvailableFrames_Locked(needed);
        if (added != needed) {
            // If we didn't add all the frames we needed, then roll back to the previous state
            LOG(ERROR) << "Rolling back to previous frame queue size";
            decreaseAvailableFrames_Locked(added);
            return false;
        }
    } else if (mFramesAllowed > bufferCount) {
        // A decrease is required
        unsigned framesToRelease = mFramesAllowed - bufferCount;
        LOG(INFO) << "Returning " << framesToRelease << " camera frame buffers";

        unsigned released = decreaseAvailableFrames_Locked(framesToRelease);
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
    GraphicBufferAllocator &alloc(GraphicBufferAllocator::get());

    unsigned added = 0;


    while (added < numToAdd) {
        unsigned pixelsPerLine;
        buffer_handle_t memHandle = nullptr;
        status_t result = alloc.allocate(mRvcamFrameWidth, mRvcamFrameHeight, mFormat, 1, mUsage,
                                         &memHandle, &pixelsPerLine, 0, "EvsV4lCamera");
        if (result != NO_ERROR) {
            LOG(ERROR) << "Error " << result << " allocating " << mRvcamFrameWidth << " x "
                       << mRvcamFrameHeight << " graphics buffer";
            break;
        }
        if (!memHandle) {
            LOG(ERROR) << "We didn't get a buffer handle back from the allocator";
            break;
        }
        if (mStride) {
            if (mStride != pixelsPerLine) {
                LOG(ERROR) << "We did not expect to get buffers with different strides!";
            }
        } else {
            // Gralloc defines stride in terms of pixels per line
            mStride = pixelsPerLine;
        }

        // Find a place to store the new buffer
        bool stored = false;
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
            mBuffers.emplace_back(memHandle);
        }

        mFramesAllowed++;
        added++;
    }

    return added;
}


unsigned EvsV4lCamera::decreaseAvailableFrames_Locked(unsigned numToRemove) {
    // Acquire the graphics buffer allocator
    GraphicBufferAllocator &alloc(GraphicBufferAllocator::get());

    unsigned removed = 0;

    for (auto&& rec : mBuffers) {
        // Is this record not in use, but holding a buffer that we can free?
        if ((rec.inUse == false) && (rec.handle != nullptr)) {
            // Release buffer and update the record so we can recognize it as "empty"
            alloc.free(rec.handle);
            rec.handle = nullptr;

            mFramesAllowed--;
            removed++;

            if (removed == numToRemove) {
                break;
            }
        }
    }

    return removed;
}


// This is the async callback from the video camera that tells us a frame is ready
void EvsV4lCamera::forwardFrame(int index, void* pData) {
    bool readyForFrame = false;
    size_t idx = 0;
    std::unique_lock<std::mutex> lock(mAccessLock);

    // Lock scope for updating shared state
    {
        // std::lock_guard<std::mutex> lock(mAccessLock);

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
        std::string filename = std::string(mDescription.v1.cameraId);
        std::replace(filename.begin(), filename.end(), '/', '_');
        filename = mDumpPath + filename + "_" + std::to_string(mFrameCounter) + ".bin";
        android::base::unique_fd fd(open(filename.c_str(),
                                         O_RDWR | O_CREAT,
                                         S_IRUSR | S_IWUSR | S_IRGRP));
        LOG(INFO) << filename << ", " << fd;
        if (fd == -1) {
            PLOG(ERROR) << "Failed to open a file, " << filename;
        } else {
            auto width = mRvcamFrameWidth;
            auto height = mRvcamFrameHeight;
            auto len = write(fd.get(), &width, sizeof(width));
            len += write(fd.get(), &height, sizeof(height));
            len += write(fd.get(), &mStride, sizeof(mStride));
            len += write(fd.get(), &mFormat, sizeof(mFormat));
            // TODO(Cody) Dump

            LOG(INFO) << len << " bytes are written to " << filename;
        }
    }

    if (!readyForFrame) {
        // We need to return the video buffer so it can capture a new frame
        // TODO(Cody) .markFrameConsumed(pV4lBuff->index);
        LOG(INFO) << "markFrameConsumed " << index;
    } else {
        // Assemble the buffer description we'll transmit below
        BufferDesc_1_1 bufDesc_1_1 = {};
        AHardwareBuffer_Desc* pDesc =
            reinterpret_cast<AHardwareBuffer_Desc *>(&bufDesc_1_1.buffer.description);
        pDesc->width = mRvcamFrameWidth;
        pDesc->height = mRvcamFrameHeight;
        pDesc->layers = 1;
        pDesc->format = mFormat;
        pDesc->usage  = mUsage;
        pDesc->stride = mStride;
        bufDesc_1_1.buffer.nativeHandle = mBuffers[idx].handle;
        bufDesc_1_1.bufferId = idx;
        bufDesc_1_1.deviceId = mDescription.v1.cameraId;
        struct timeval tv;
        gettimeofday(&tv, NULL);
        // timestamp in microseconds.
        bufDesc_1_1.timestamp = tv.tv_sec * 1e+6 + tv.tv_usec;

        const auto sizeInRGBA = pDesc->width * pDesc->height * kBytesPerPixelRGBA;
        if (mColorSpaceConversionBuffer.size() < sizeInRGBA) {
            mColorSpaceConversionBuffer.resize(sizeInRGBA);
        }

#if 0
        // Lock our output buffer for writing
        // TODO(b/145459970): Sometimes, physical camera device maps a buffer
        // into the address that is about to be unmapped by another device; this
        // causes SEGV_MAPPER.
        void *targetPixels = nullptr;
        GraphicBufferMapper &mapper = GraphicBufferMapper::get();
        status_t result =
            mapper.lock(bufDesc_1_1.buffer.nativeHandle,
                        GRALLOC_USAGE_SW_WRITE_OFTEN | GRALLOC_USAGE_SW_READ_NEVER,
                        android::Rect(pDesc->width, pDesc->height),
                        (void **)&targetPixels);

        // If we failed to lock the pixel buffer, we're about to crash, but log it first
        if (!targetPixels) {
            // TODO(b/145457727): When EvsHidlTest::CameraToDisplayRoundTrip
            // test case was repeatedly executed, EVS occasionally fails to map
            // a buffer.
            LOG(ERROR) << "Camera failed to gain access to image buffer for writing - "
                       << " status: " << statusToString(result)
                       << " , error: " << strerror(errno);
        }

        // Transfer the video image into the output buffer, making any needed
        // format conversion along the way
        mFillBufferFromVideo(bufDesc_1_1, (uint8_t *)targetPixels, pData,
                             mColorSpaceConversionBuffer.data(), mStride);

        // Unlock the output buffer
        mapper.unlock(bufDesc_1_1.buffer.nativeHandle);
#else
        mFillBufferFromVideo(bufDesc_1_1, (uint8_t *)nullptr, pData,
                             mColorSpaceConversionBuffer.data(), mStride);
#endif

        // Give the video frame back to the underlying device for reuse
        // Note that we do this before making the client callback to give the
        // underlying camera more time to capture the next frame
        // TODO(Cody) .markFrameConsumed(pV4lBuff->index);

        // Issue the (asynchronous) callback to the client -- can't be holding
        // the lock
        bool flag = false;
        if (mStream_1_1 != nullptr) {
            hidl_vec<BufferDesc_1_1> frames;
            frames.resize(1);
            frames[0] = bufDesc_1_1;
            lock.unlock();
            auto result = mStream_1_1->deliverFrame_1_1(frames);
            lock.lock();
            flag = result.isOk();
        } else if (mStream != nullptr) {
            BufferDesc_1_0 bufDesc_1_0 = {
                pDesc->width,
                pDesc->height,
                pDesc->stride,
                bufDesc_1_1.pixelSize,
                static_cast<uint32_t>(pDesc->format),
                static_cast<uint32_t>(pDesc->usage),
                bufDesc_1_1.bufferId,
                bufDesc_1_1.buffer.nativeHandle
            };

            lock.unlock();
            auto result = mStream->deliverFrame(bufDesc_1_0);
            lock.lock();
            flag = result.isOk();
        }

        if (flag) {
            //LOG(DEBUG) << "Delivered " << bufDesc_1_1.buffer.nativeHandle.getNativeHandle()
            //           << " as id " << bufDesc_1_1.bufferId;
        } else {
            // This can happen if the client dies and is likely unrecoverable.
            // To avoid consuming resources generating failing calls, we stop sending
            // frames.  Note, however, that the stream remains in the "STREAMING" state
            // until cleaned up on the main thread.
            LOG(ERROR) << "Frame delivery call failed in the transport layer.";

            // Since we didn't actually deliver it, mark the frame as available
            mBuffers[idx].inUse = false;

            mFramesInUse--;
        }
    }

    // Increse a frame counter
    ++mFrameCounter;
}

bool EvsV4lCamera::convertToV4l2CID(CameraParam id, uint32_t& v4l2cid) {
    (void)id;
    (void)v4l2cid;
    return false;
}

sp<EvsV4lCamera> EvsV4lCamera::Create(const char* deviceName,
                                      std::vector<rvcam_input_t> rvcamInputLists) {
    unique_ptr<ConfigManager::CameraInfo> nullCamInfo = nullptr;

    return Create(deviceName, rvcamInputLists, nullCamInfo);
}

sp<EvsV4lCamera> EvsV4lCamera::Create(const char* deviceName,
                                      std::vector<rvcam_input_t> rvcamInputLists,
                                      unique_ptr<ConfigManager::CameraInfo>& camInfo,
                                      const Stream* requestedStreamCfg) {
    (void)requestedStreamCfg;
    LOG(INFO) << "Create " << deviceName;
    std::vector<rvcam_input_t> inputLists = rvcamInputLists;
    sp<EvsV4lCamera> evsCamera = new EvsV4lCamera(deviceName, camInfo);
    if (evsCamera == nullptr || inputLists.size() == 0) {
        LOG(ERROR) << "Failed to new EvsCamera no memory";
        return nullptr;
    }

    int cam_id = 0;
    sscanf(deviceName, "%d", &cam_id);

    auto it =
            std::find_if(std::begin(inputLists), std::end(inputLists), [cam_id](const auto& input) {
                return static_cast<int>(input.vir_id) == cam_id;
            });
    if (it == inputLists.end()) {
        LOG(ERROR) << "Creating EvsCamera that is not in input list";
        return nullptr;
    }

    evsCamera->mRvcamFrameWidth = it->res[0].width;
    evsCamera->mRvcamFrameHeight = it->res[0].height;
    evsCamera->mRvcamFrameFormat = it->color_fmt[0];

    evsCamera->mRvcamContext = rvcam_open(static_cast<int>(it->vir_id));
    if (evsCamera->mRvcamContext == nullptr) {
        LOG(ERROR) << "Failed call rvcam_open";
        return nullptr;
    }

    rvcam_param_value_t param_value;
    param_value.buf_mode = RVCAM_BUFFER_MODE_EXTERNAL;
    auto ret = rvcam_s_param(evsCamera->mRvcamContext, RVCAM_PARAM_BUFFER_MODE, &param_value);
    if (ret != OK) {
        LOG(ERROR) << "rvcam_s_param buffer mode failed";
    }

    // List available camera parameters
    // TODO(Cody)

    // Please note that the buffer usage flag does not come from a given stream
    // configuration.
    evsCamera->mUsage  = GRALLOC_USAGE_HW_TEXTURE     |
                         GRALLOC_USAGE_SW_READ_RARELY |
                         GRALLOC_USAGE_SW_WRITE_OFTEN;

    return evsCamera;
}

using android::base::Result;
using android::base::Error;
Result<void> EvsV4lCamera::startDumpFrames(const std::string& path) {
    struct stat info;
    if (stat(path.c_str(), &info) != 0) {
        return Error(BAD_VALUE) << "Cannot access " << path;
    } else if (!(info.st_mode & S_IFDIR)) {
        return Error(BAD_VALUE) << path << " is not a directory";
    }

    mDumpPath = path;
    mDumpFrame = true;

    return {};
}


Result<void> EvsV4lCamera::stopDumpFrames() {
    if (!mDumpFrame) {
        return Error(INVALID_OPERATION) << "Device is not dumping frames";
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
                    (uint64_t)FrameBufferUsage::kSwWriteOften |
                    (uint64_t)FrameBufferUsage::kSwReadOften,
    };

    mGraphBuffers.clear();

    for (int i = 0; i < count; i++) {
        FrameBuffer* b = nullptr;
        auto ret = mGraphAllocator.Allocate(info, &b);
        if (ret != OK || b == nullptr) {
            LOG(ERROR) << "Failed to allocate buffer";
            mGraphBuffers.clear();
            return false;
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

    for (int i = 0; i < mGraphBuffers.size(); i++) {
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
        mRvcamBuffers.buffers[i].planes[0].p_buf = reinterpret_cast<uintptr_t>(hndl);
        mRvcamBuffers.buffers[i].planes[0].size = mGraphBuffers[i]->size();
        LOG(ERROR) << "allocate buffer cookies : " << i << " : " << mRvcamBuffers.buffers[i].cookies << ", fd : " << hndl->data[0];
    }

    return true;
}

} // namespace implementation
} // namespace V1_1
} // namespace evs
} // namespace automotive
} // namespace hardware
} // namespace android
