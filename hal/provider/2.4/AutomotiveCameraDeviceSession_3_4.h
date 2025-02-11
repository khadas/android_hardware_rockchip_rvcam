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

#ifndef ANDROID_HARDWARE_CAMERA_DEVICE_V3_4_EXTAUTOMOTIVECAMERADEVICESESSION_H
#define ANDROID_HARDWARE_CAMERA_DEVICE_V3_4_EXTAUTOMOTIVECAMERADEVICESESSION_H

#include "AutomotiveCameraUtils_3_4.h"
#include "CameraMetadata.h"
#include "Exif.h"
#include "HandleImporter.h"
#include "android-base/unique_fd.h"
#include "utils/KeyedVector.h"
#include "utils/Mutex.h"
#include "utils/Thread.h"

#include <android/hardware/camera/device/3.2/ICameraDevice.h>
#include <android/hardware/camera/device/3.4/ICameraDeviceSession.h>
#include <fmq/MessageQueue.h>
#include <hidl/MQDescriptor.h>
#include <hidl/Status.h>
#include <include/convert.h>
#include <rvcam/buf/frame_buffer.h>
#include <rvcam/buf/frame_buffer_allocator.h>
#include <rvcam/imgproc/image_operator.h>
#include <rvcam/imgproc/rga_image_operator.h>
#include <rvcam/rvcam_api.h>

#include <chrono>
#include <condition_variable>
#include <deque>
#include <list>
#include <unordered_map>
#include <unordered_set>

#ifdef RK_HW_JPEG_DECODER
#include <MpiJpegEncoder.h>
#include <RkExifInfo.h>
#endif

namespace android {
namespace hardware {
namespace camera {
namespace device {
namespace V3_4 {
namespace implementation {

using ::android::Mutex;
using ::android::sp;
using ::android::base::unique_fd;
using ::android::hardware::hidl_string;
using ::android::hardware::hidl_vec;
using ::android::hardware::kSynchronizedReadWrite;
using ::android::hardware::MessageQueue;
using ::android::hardware::MQDescriptorSync;
using ::android::hardware::Return;
using ::android::hardware::Void;
using ::android::hardware::camera::automotive::common::ExternalCameraConfig;
using ::android::hardware::camera::automotive::common::Size;
using ::android::hardware::camera::automotive::common::SizeHasher;
using ::android::hardware::camera::common::V1_0::Status;
using ::android::hardware::camera::common::V1_0::helper::ExifUtils;
using ::android::hardware::camera::common::V1_0::helper::HandleImporter;
using ::android::hardware::camera::device::V3_2::BufferCache;
using ::android::hardware::camera::device::V3_2::BufferStatus;
using ::android::hardware::camera::device::V3_2::CameraBlob;
using ::android::hardware::camera::device::V3_2::CameraBlobId;
using ::android::hardware::camera::device::V3_2::CameraMetadata;
using ::android::hardware::camera::device::V3_2::CaptureRequest;
using ::android::hardware::camera::device::V3_2::CaptureResult;
using ::android::hardware::camera::device::V3_2::DataspaceFlags;
using ::android::hardware::camera::device::V3_2::ErrorCode;
using ::android::hardware::camera::device::V3_2::ICameraDeviceCallback;
using ::android::hardware::camera::device::V3_2::MsgType;
using ::android::hardware::camera::device::V3_2::NotifyMsg;
using ::android::hardware::camera::device::V3_2::RequestTemplate;
using ::android::hardware::camera::device::V3_2::Stream;
using ::android::hardware::camera::device::V3_2::StreamConfigurationMode;
using ::android::hardware::camera::device::V3_2::StreamRotation;
using ::android::hardware::camera::device::V3_2::StreamType;
using ::android::hardware::camera::device::V3_4::HalStreamConfiguration;
using ::android::hardware::camera::device::V3_4::ICameraDeviceSession;
using ::android::hardware::camera::device::V3_4::StreamConfiguration;
using ::android::hardware::graphics::common::V1_0::BufferUsage;
using ::android::hardware::graphics::common::V1_0::Dataspace;
using ::android::hardware::graphics::common::V1_0::PixelFormat;

using ::rockchip::rvcam::FrameBuffer;
using ::rockchip::rvcam::FrameBufferInfo;
using ::rockchip::rvcam::FrameBufferOwner;
using ::rockchip::rvcam::FrameBufferUsage;
using ::rockchip::rvcam::GrallocFrameBuffer;
using ::rockchip::rvcam::GrallocFrameBufferAllocator;
using ::rockchip::rvcam::ImageBuffer;
using ::rockchip::rvcam::ImageOperator;
using ::rockchip::rvcam::ImageRect;
using ::rockchip::rvcam::ImageTransform;
using ::rockchip::rvcam::RgaImageOperator;

struct AutomotiveCameraDeviceSession : public virtual RefBase,
                                       public virtual OutputThreadInterface {
    AutomotiveCameraDeviceSession(const sp<ICameraDeviceCallback>&, const ExternalCameraConfig& cfg,
                                  const std::vector<SupportedV4L2Format>& sortedFormats,
                                  const CroppingType& croppingType,
                                  const common::V1_0::helper::CameraMetadata& chars,
                                  const std::string& cameraId, rvcam_hndl_t handle);
    virtual ~AutomotiveCameraDeviceSession();
    // Call by CameraDevice to dump active device states
    void dumpState(const native_handle_t*);
    // Caller must use this method to check if CameraDeviceSession ctor failed
    bool isInitFailed();
    bool isClosed();

    // Retrieve the HIDL interface, split into its own class to avoid inheritance issues when
    // dealing with minor version revs and simultaneous implementation and interface inheritance
    virtual sp<ICameraDeviceSession> getInterface() {
        return new TrampolineSessionInterface_3_4(this);
    }

    int getStreamId() { return std::atoi(mCameraId.c_str()) - mCfg.cameraIdOffset; }
    void rvcamCallbackImpl(int stream_id, rvcam_event_t event_id, rvcam_event_payload_t* p_payload);

    // get crop region or rotate angle from request setting
    int requestSettingsProcess(HalStreamBuffer& halBuf,
                               const common::V1_0::helper::CameraMetadata& settings,
                               ImageRect& rect, ImageTransform& rotate);
    int getScaleCropRegion(HalStreamBuffer& halBuf, ImageRect& inRect, ImageRect& outRect);
    int getRotateCropRegion(HalStreamBuffer& halBuf, ImageRect& outRect);

    static const int kMaxProcessedStream = 2;
    static const int kMaxStallStream = 1;
    static const uint32_t kMaxBytesPerPixel = 2;

    class OutputThread : public android::Thread {
    public:
        OutputThread(wp<OutputThreadInterface> parent, CroppingType,
                     const common::V1_0::helper::CameraMetadata&);
        virtual ~OutputThread();

        Status allocateIntermediateBuffers(const Size& v4lSize, const Size& thumbSize,
                                           const hidl_vec<Stream>& streams,
                                           uint32_t blobBufferSize);
        Status submitRequest(const std::shared_ptr<HalRequest>&);
        void flush();
        void dump(int fd);
        bool threadLoop() override;

        void setExifMakeModel(const std::string& make, const std::string& model);

        // The remaining request list is returned for offline processing
        std::list<std::shared_ptr<HalRequest>> switchToOffline();

        bool isSubDevice() {
            auto parent = mParent.promote();
            return parent->isSubDevice();
        }

        ::rockchip::rvcam::FrameBuffer* getFrameBuffer(uint32_t index) {
            auto parent = mParent.promote();
            return reinterpret_cast<::rockchip::rvcam::FrameBuffer*>(parent->getFrameBuffer(index));
        }

        sp<GraphicAllocatedFrame> getNv12Frame() { return mNv12Frame; }

        // Methods to request output buffer in parallel
        // No-op for device@3.4. Implemented in device@3.5
        virtual int requestBufferStart(const std::vector<HalStreamBuffer>&) { return 0; }
        virtual int waitForBufferRequestDone(
                /*out*/ std::vector<HalStreamBuffer>*) {
            return 0;
        }

    protected:
        static const int kFlushWaitTimeoutSec = 3;  // 3 sec
        static const int kReqWaitTimeoutMs = 33;    // 33ms
        static const int kReqWaitTimesMax = 90;     // 33ms * 90 ~= 3 sec

        void waitForNextRequest(std::shared_ptr<HalRequest>* out);
        void signalRequestDone();

        int cropAndScaleLocked(sp<GraphicAllocatedFrame>& in, const Size& outSize, YCbCrLayout* out);

        int cropAndScaleThumbLocked(sp<GraphicAllocatedFrame>& in, const Size& outSize, YCbCrLayout* out);

        int createJpegLocked(HalStreamBuffer& halBuf,
                             const common::V1_0::helper::CameraMetadata& settings);

        void clearIntermediateBuffers();

        void jpegEncoderInit();
        void jpegEncoderDeinit();

        const wp<OutputThreadInterface> mParent;
        const CroppingType mCroppingType;
        const common::V1_0::helper::CameraMetadata mCameraCharacteristics;

        mutable std::mutex mRequestListLock;       // Protect acccess to mRequestList,
                                                   // mProcessingRequest and mProcessingFrameNumer
        std::condition_variable mRequestCond;      // signaled when a new request is submitted
        std::condition_variable mRequestDoneCond;  // signaled when a request is done processing
        std::list<std::shared_ptr<HalRequest>> mRequestList;
        bool mProcessingRequest = false;
        uint32_t mProcessingFrameNumer = 0;

        // V4L2 frameIn
        // (MJPG decode)-> mYu12Frame
        // (Scale)-> mScaledYu12Frames
        // (Format convert) -> output gralloc frames
        mutable std::mutex mBufferLock;  // Protect access to intermediate buffers
        sp<GraphicAllocatedFrame> mNv12Frame;
        sp<GraphicAllocatedFrame> mNv12ThumbFrame;
        sp<GraphicAllocatedFrame> mScaledNv12Frame;
        std::unordered_map<Size, sp<AllocatedFrame>, SizeHasher> mIntermediateBuffers;
        std::unordered_map<Size, sp<AllocatedFrame>, SizeHasher> mScaledNv12Frames;
        YCbCrLayout mNv12FrameLayout;
        YCbCrLayout mNv12ThumbFrameLayout;
        YCbCrLayout mScaledNv12FrameLayout;
        uint32_t mBlobBufferSize = 0;  // 0 -> HAL derive buffer size, else: use given size

        std::string mExifMake;
        std::string mExifModel;

        bool mIsEncoderSetup = false;
#ifdef RK_HW_JPEG_DECODER
        MpiJpegEncoder mHWJpegEncoder;
#endif
    };

protected:
    // Methods from ::android::hardware::camera::device::V3_2::ICameraDeviceSession follow

    Return<void> constructDefaultRequestSettings(
            RequestTemplate, ICameraDeviceSession::constructDefaultRequestSettings_cb _hidl_cb);

    Return<void> configureStreams(const V3_2::StreamConfiguration&,
                                  ICameraDeviceSession::configureStreams_cb);

    Return<void> getCaptureRequestMetadataQueue(
            ICameraDeviceSession::getCaptureRequestMetadataQueue_cb);

    Return<void> getCaptureResultMetadataQueue(
            ICameraDeviceSession::getCaptureResultMetadataQueue_cb);

    Return<void> processCaptureRequest(const hidl_vec<CaptureRequest>&,
                                       const hidl_vec<BufferCache>&,
                                       ICameraDeviceSession::processCaptureRequest_cb);

    Return<Status> flush();
    Return<void> close(bool callerIsDtor = false);

    Return<void> configureStreams_3_3(const V3_2::StreamConfiguration&,
                                      ICameraDeviceSession::configureStreams_3_3_cb);

    bool allocRvcamInternalBuffers(uint32_t count);
    Return<void> configureStreams_3_4(const V3_4::StreamConfiguration& requestedConfiguration,
                                      ICameraDeviceSession::configureStreams_3_4_cb _hidl_cb);

    Return<void> processCaptureRequest_3_4(
            const hidl_vec<V3_4::CaptureRequest>& requests,
            const hidl_vec<V3_2::BufferCache>& cachesToRemove,
            ICameraDeviceSession::processCaptureRequest_3_4_cb _hidl_cb);

protected:
    int getReqestSettingsFromHidl(const CaptureRequest& request);

    // Methods from OutputThreadInterface
    bool internalProcessCaptureRequest(const CaptureRequest& request,
                                       std::vector<HalStreamBuffer>& halBufs,
                                       hidl_vec<buffer_handle_t*>& allBufPtrs,
                                       hidl_vec<int>& allFences, std::vector<uint64_t>& allCookies,
                                       std::vector<bool>& fenceTimeouts, int& numProcessed);

    Status importBuffer(int32_t streamId, uint64_t bufId, buffer_handle_t buf,
                        /*out*/ buffer_handle_t** outBufPtr, bool allowEmptyBuf) override;

    Status processCaptureResult(std::shared_ptr<HalRequest>&) override;

    Status processCaptureRequestError(
            const std::shared_ptr<HalRequest>&,
            /*out*/ std::vector<NotifyMsg>* msgs = nullptr,
            /*out*/ std::vector<CaptureResult>* results = nullptr) override;

    ssize_t getJpegBufferSize(uint32_t width, uint32_t height) const override;

    bool isSubDevice() const override { return false; }

    void notifyError(uint32_t frameNumber, int32_t streamId, ErrorCode ec) override;
    // End of OutputThreadInterface methods

    Status constructDefaultRequestSettingsRaw(RequestTemplate type,
                                              V3_2::CameraMetadata* outMetadata);

    bool initialize();
    // To init/close different version of output thread
    virtual void initOutputThread();
    virtual void closeOutputThread();
    void closeOutputThreadImpl();

    Status initStatus() const;
    status_t initDefaultRequests();
    status_t fillCaptureResult(common::V1_0::helper::CameraMetadata& md, nsecs_t timestamp);
    Status configureStreams(
            const V3_2::StreamConfiguration&, V3_3::HalStreamConfiguration* out,
            // Only filled by configureStreams_3_4, and only one blob stream supported
            uint32_t blobBufferSize = 0);
    // fps = 0.0 means default, which is
    // slowest fps that is at least 30, or fastest fps if 30 is not supported
    int configureV4l2StreamLocked(const SupportedV4L2Format& fmt, double fps = 0.0);
    int v4l2StreamOffLocked();
    int setV4l2FpsLocked(double fps);
    static Status isStreamCombinationSupported(
            const V3_2::StreamConfiguration& config,
            const std::vector<SupportedV4L2Format>& supportedFormats,
            const ExternalCameraConfig& devCfg);

    // TODO(AOSP): change to unique_ptr for better tracking
    std::unique_ptr<V4L2Frame> dequeueV4l2FrameLocked(const std::vector<uint64_t> allCookies,
                                         /*out*/ std::vector<int>& allReleaseFences,
                                         /*out*/ nsecs_t* shutterTs);  // Called with mLock hold

    std::unique_ptr<V4L2Frame> dequeueV4l2FrameLocked(/*out*/ nsecs_t* shutterTs);  // Called with mLock hold

    void enqueueV4l2Frame(const std::shared_ptr<V4L2Frame>&);

    Status closeUnlocked(bool callerIsDtor);

    // Check if input Stream is one of supported stream setting on this device
    static bool isSupported(const Stream& stream,
                            const std::vector<SupportedV4L2Format>& supportedFormats,
                            const ExternalCameraConfig& cfg);

    // Validate and import request's output buffers and acquire fence
    virtual Status importRequestLocked(const CaptureRequest& request,
                                       hidl_vec<buffer_handle_t*>& allBufPtrs,
                                       hidl_vec<int>& allFences);

    Status importRequestLockedImpl(const CaptureRequest& request,
                                   hidl_vec<buffer_handle_t*>& allBufPtrs, hidl_vec<int>& allFences,
                                   // Optional argument for ICameraDeviceSession@3.5 impl
                                   bool allowEmptyBuf = false);

    Status importBufferLocked(int32_t streamId, uint64_t bufId, buffer_handle_t buf,
                              /*out*/ buffer_handle_t** outBufPtr, bool allowEmptyBuf);

    static void cleanupInflightFences(hidl_vec<int>& allFences, size_t numFences);
    void cleanupBuffersLocked(int id);
    void updateBufferCaches(const hidl_vec<BufferCache>& cachesToRemove);

    Status processOneCaptureRequest(const CaptureRequest& request);

    Status processOneCaptureRequest(const CaptureRequest& request,
                                    const std::vector<HalStreamBuffer> halBufs,
                                    const hidl_vec<buffer_handle_t*> allBufPtrs,
                                    const hidl_vec<int> allFences,
                                    const std::vector<uint64_t> allCookies);

    void notifyShutter(uint32_t frameNumber, nsecs_t shutterTs);
    void invokeProcessCaptureResultCallback(hidl_vec<CaptureResult>& results, bool tryWriteFmq);

    Size getMaxJpegResolution() const;
    Size getMaxThumbResolution() const;

    int waitForV4L2BufferReturnLocked(std::unique_lock<std::mutex>& lk);

    // Protect (most of) HIDL interface methods from synchronized-entering
    mutable Mutex mInterfaceLock;

    mutable Mutex mLock;  // Protect all private members except otherwise noted
    const sp<ICameraDeviceCallback> mCallback;
    const ExternalCameraConfig& mCfg;
    const common::V1_0::helper::CameraMetadata mCameraCharacteristics;
    const std::vector<SupportedV4L2Format> mSupportedFormats;
    const CroppingType mCroppingType;
    const std::string mCameraId;

    // device is closed either
    //    - closed by user
    //    - init failed
    //    - camera disconnected
    bool mClosed = false;
    bool mInitialized = false;
    bool mInitFail = false;
    bool mFirstRequest = false;
    common::V1_0::helper::CameraMetadata mLatestReqSetting;

    bool mV4l2Streaming = false;
    SupportedV4L2Format mV4l2StreamingFmt;
    double mV4l2StreamingFps = 0.0;
    size_t mV4L2BufferCount = 0;

    static const int kBufferWaitTimeoutSec =
            3;                   // TODO(AOSP): handle long exposure (or not allowing)
    std::mutex mV4l2BufferLock;  // protect the buffer count and condition below
    std::condition_variable mV4L2BufferReturned;
    size_t mNumDequeuedV4l2Buffers = 0;
    uint32_t mMaxV4L2BufferSize = 0;

    // Not protected by mLock (but might be used when mLock is locked)
    sp<OutputThread> mOutputThread;

    // Stream ID -> Camera3Stream cache
    std::unordered_map<int, Stream> mStreamMap;

    std::mutex mInflightFramesLock;  // protect mInflightFrames
    std::unordered_set<uint32_t> mInflightFrames;

    // Stream ID -> circulating buffers map
    std::map<int, CirculatingBuffers> mCirculatingBuffers;
    // Protect mCirculatingBuffers, must not lock mLock after acquiring this lock
    mutable Mutex mCbsLock;

    std::mutex mAfTriggerLock;  // protect mAfTrigger
    bool mAfTrigger = false;

    uint32_t mBlobBufferSize = 0;

    static HandleImporter sHandleImporter;

    /* Beginning of members not changed after initialize() */
    using RequestMetadataQueue = MessageQueue<uint8_t, kSynchronizedReadWrite>;
    std::unique_ptr<RequestMetadataQueue> mRequestMetadataQueue;
    using ResultMetadataQueue = MessageQueue<uint8_t, kSynchronizedReadWrite>;
    std::shared_ptr<ResultMetadataQueue> mResultMetadataQueue;

    // Protect against invokeProcessCaptureResultCallback()
    Mutex mProcessCaptureResultLock;

    std::unordered_map<RequestTemplate, CameraMetadata> mDefaultRequests;

    const Size mMaxThumbResolution;
    const Size mMaxJpegResolution;

    std::string mExifMake;
    std::string mExifModel;
    /* End of members not changed after initialize() */

    rvcam_hndl_t mRvcamContext{nullptr};
    uint32_t mRvcamFrameWidth{1920};
    uint32_t mRvcamFrameHeight{1440};
    rvcam_color_fmt_t mRvcamFrameFormat{RVCAM_FMT_NV12};
    ::rockchip::rvcam::GrallocFrameBufferAllocator mGraphAllocator{};
    rvcam_buffers_t mRvcamBuffers{};
    std::vector<std::unique_ptr<::rockchip::rvcam::FrameBuffer>> mGraphBuffers{};
    std::mutex mRvcamBufferLock;
    std::condition_variable mRvcamBufferReadyCond;
    std::vector<uint64_t> mRvcamBufferIndexes{};
    bool mIsRvcamSetupDone = false;

    std::atomic<uint64_t> preTimestamp{0};

private:
    struct TrampolineSessionInterface_3_4 : public ICameraDeviceSession {
        explicit TrampolineSessionInterface_3_4(sp<AutomotiveCameraDeviceSession> parent) :
              mParent(parent) {}

        Return<void> constructDefaultRequestSettings(
                RequestTemplate type,
                V3_3::ICameraDeviceSession::constructDefaultRequestSettings_cb _hidl_cb) override {
            return mParent->constructDefaultRequestSettings(type, _hidl_cb);
        }

        Return<void> configureStreams(
                const V3_2::StreamConfiguration& requestedConfiguration,
                V3_3::ICameraDeviceSession::configureStreams_cb _hidl_cb) override {
            return mParent->configureStreams(requestedConfiguration, _hidl_cb);
        }

        Return<void> processCaptureRequest(
                const hidl_vec<V3_2::CaptureRequest>& requests,
                const hidl_vec<V3_2::BufferCache>& cachesToRemove,
                V3_3::ICameraDeviceSession::processCaptureRequest_cb _hidl_cb) override {
            return mParent->processCaptureRequest(requests, cachesToRemove, _hidl_cb);
        }

        Return<void> getCaptureRequestMetadataQueue(
                V3_3::ICameraDeviceSession::getCaptureRequestMetadataQueue_cb _hidl_cb) override {
            return mParent->getCaptureRequestMetadataQueue(_hidl_cb);
        }

        Return<void> getCaptureResultMetadataQueue(
                V3_3::ICameraDeviceSession::getCaptureResultMetadataQueue_cb _hidl_cb) override {
            return mParent->getCaptureResultMetadataQueue(_hidl_cb);
        }

        Return<Status> flush() override { return mParent->flush(); }

        Return<void> close() override { return mParent->close(); }

        Return<void> configureStreams_3_3(const V3_2::StreamConfiguration& requestedConfiguration,
                                          configureStreams_3_3_cb _hidl_cb) override {
            return mParent->configureStreams_3_3(requestedConfiguration, _hidl_cb);
        }

        Return<void> configureStreams_3_4(const V3_4::StreamConfiguration& requestedConfiguration,
                                          configureStreams_3_4_cb _hidl_cb) override {
            return mParent->configureStreams_3_4(requestedConfiguration, _hidl_cb);
        }

        Return<void> processCaptureRequest_3_4(
                const hidl_vec<V3_4::CaptureRequest>& requests,
                const hidl_vec<V3_2::BufferCache>& cachesToRemove,
                ICameraDeviceSession::processCaptureRequest_3_4_cb _hidl_cb) override {
            return mParent->processCaptureRequest_3_4(requests, cachesToRemove, _hidl_cb);
        }

    private:
        sp<AutomotiveCameraDeviceSession> mParent;
    };
};

}  // namespace implementation
}  // namespace V3_4
}  // namespace device
}  // namespace camera
}  // namespace hardware
}  // namespace android

#endif  // ANDROID_HARDWARE_CAMERA_DEVICE_V3_4_EXTAUTOMOTIVECAMERADEVICESESSION_H
