/*
 *
 * Copyright (C) 2019-2025 Rockchip Electronics Co., Ltd. All Rights Reserved.
 *
 * This source code is protected under international copyright law.  All rights
 * reserved and protected by the copyright holders.
 * This file is confidential and only available to authorized individuals with the
 * permission of the copyright holders.  If you encounter this file and do not have
 * permission, please contact the copyright holders and delete this file.
 *
 */
#include <aidl/android/frameworks/automotive/display/DisplayDesc.h>
#include <aidl/android/frameworks/automotive/display/ICarDisplayProxy.h>
#include <aidlcommonsupport/NativeHandle.h>
#include <android-base/logging.h>
#include <android/binder_ibinder.h>
#include <android/binder_manager.h>
#include <android/binder_process.h>
#include <android/binder_status.h>
#include <android/native_window.h>
#include <bufferqueueconverter/BufferQueueConverter.h>
#include <rvcam/base/io_thread.h>
#include <rvcam/base/log.h>
#include <rvcam/buf/frame_buffer.h>
#include <rvcam/buf/frame_buffer_allocator.h>
#include <rvcam/imgproc/image_operator.h>
#include <rvcam/imgproc/rga_image_operator.h>
#include <rvcam/rvcam_api.h>
#include <rvcam/v4l2/v4l2_sub_device.h>
#include <rvcam/v4l2/v4l2_video_device.h>
#include <ui/DisplayMode.h>
#include <ui/DisplayState.h>
#include <ui/Rotation.h>
#include <vndk/hardware_buffer.h>

#include <errno.h>
#include <stdint.h>
#include <string.h>
#include <unistd.h>

#define CAPTURE_IMAGE_WIDTH 1920
#define CAPTURE_IMAGE_HEIGHT 1440
#define CAPTURE_IMAGE_FORMAT V4L2_PIX_FMT_NV16
#define CAPTURE_IMAGE_BPP 16

#define DISPLAY_IMAGE_WIDTH 1920
#define DISPLAY_IMAGE_HEIGHT 720

namespace rockchip {
namespace rvcam {

using ::aidl::android::frameworks::automotive::display::DisplayDesc;
using ::aidl::android::frameworks::automotive::display::ICarDisplayProxy;
using ::aidl::android::frameworks::automotive::display::Rotation;
using ::aidl::android::hardware::common::NativeHandle;
using ::android::sp;
using ::android::SurfaceHolder;
using ::android::hardware::hidl_handle;
using ::android::hardware::Return;
using ::android::hardware::Void;
using ::android::hardware::graphics::bufferqueue::V2_0::ConnectionType;
using ::android::hardware::graphics::bufferqueue::V2_0::IGraphicBufferProducer;
using ::rockchip::rvcam::Thread;

constexpr std::string_view kDisplayServiceInstanceName = "/default";

#define ASSERT(cond)                                                    \
    do {                                                                \
        if (!(cond)) {                                                  \
            ALOGE(">>>>>> ASSERT FAILURE %s : %d", __func__, __LINE__); \
            exit(EXIT_FAILURE);                                         \
        }                                                               \
    } while (0)

#define ASSERT_NE(a, b) \
    do {                \
        ASSERT(a != b); \
    } while (0)

#define ASSERT_EQ(a, b) \
    do {                \
        ASSERT(a == b); \
    } while (0)

template <typename T>
struct Callback;

template <typename Ret, typename... Params>
struct Callback<Ret(Params...)> {
    template <typename... Args>
    static Ret callback(Args... args) {
        return func(args...);
    }
    static std::function<Ret(Params...)> func;
};

namespace {

using ::aidl::android::frameworks::automotive::display::DisplayDesc;
using ::aidl::android::frameworks::automotive::display::ICarDisplayProxy;
using ::aidl::android::hardware::common::NativeHandle;

android::sp<HGraphicBufferProducer> convertNativeHandleToHGBP(const NativeHandle& aidlHandle) {
    native_handle_t* handle = ::android::dupFromAidl(aidlHandle);
    if (handle == nullptr || handle->numFds != 0 ||
        handle->numInts < std::ceil(sizeof(size_t) / sizeof(int))) {
        LOG(ERROR) << "Invalid native handle";
        return nullptr;
    }
    android::hardware::hidl_vec<uint8_t> halToken;
    halToken.setToExternal(reinterpret_cast<uint8_t*>(const_cast<int*>(&(handle->data[1]))),
                           handle->data[0]);
    android::sp<HGraphicBufferProducer> hgbp =
            HGraphicBufferProducer::castFrom(::android::retrieveHalInterface(halToken));
    return std::move(hgbp);
}

}  // namespace

template <typename Ret, typename... Params>
std::function<Ret(Params...)> Callback<Ret(Params...)>::func;

class RvcamApiSample {
public:
    RvcamApiSample() { android_fdsan_set_error_level(ANDROID_FDSAN_ERROR_LEVEL_WARN_ALWAYS); }
    virtual ~RvcamApiSample() = default;

    void EventCallback(rvcam_hndl_t hndl, rvcam_hndl_t ctx, rvcam_event_t event_id,
                       rvcam_event_payload_t* p_payload) {
        (void)ctx;
        (void)hndl;
        std::lock_guard<std::mutex> lg(lock_);

        LOG_DEBUG("rvcam_hidl", "handle event id %d payload %u",
                  static_cast<int>(event_id), p_payload->uint_payload);
        int idx = p_payload->uint_payload;

        mRvcamBufferIndexes.push_back(idx);
        mRvcamBufferReadyCond.notify_one();
    }

    void SetUpDisplay() {
        const std::string displayServiceInstanceName = std::string(ICarDisplayProxy::descriptor) +
                std::string(kDisplayServiceInstanceName);
        carWindowService = ICarDisplayProxy::fromBinder(::ndk::SpAIBinder(
                AServiceManager_waitForService(displayServiceInstanceName.data())));
        ASSERT_NE(nullptr, carWindowService.get());

        uint32_t width;
        uint32_t height;
        DisplayDesc desc;
        auto status = carWindowService->getDisplayInfo(displayId, &desc);
        ASSERT_EQ(status.isOk(), true);

        width = desc.width;
        height = desc.height;
        if (desc.orientation != Rotation::ROTATION_0 &&
            desc.orientation != Rotation::ROTATION_180) {
            // rotate
            std::swap(width, height);
        }

#if 0
        // Get a Surface object.
        aidl::android::view::Surface shimSurface;
        status = carWindowService->getSurface(displayId, &shimSurface);
        ASSERT_EQ(status.isOk(), true);

        window = shimSurface.get();
        ASSERT_NE(nullptr, window);
        ASSERT_EQ(desc.width, ANativeWindow_getWidth(window));
        ASSERT_EQ(desc.height, ANativeWindow_getHeight(window));
#else
        NativeHandle handle;
        status = carWindowService->getHGraphicBufferProducer(displayId, &handle);
        ASSERT_EQ(status.isOk(), true);

        gfxBufferProducer = convertNativeHandleToHGBP(handle);
        ASSERT_NE(gfxBufferProducer, nullptr);

        surfaceHolder = getSurfaceFromHGBP(gfxBufferProducer);
        ASSERT_NE(surfaceHolder, nullptr);

        window = getNativeWindow(surfaceHolder.get());
        ASSERT_NE(window, nullptr);
#endif

        ANativeWindow_acquire(window);

        [[maybe_unused]] auto err =
                ANativeWindow_setBuffersGeometry(window, width, height, WINDOW_FORMAT_RGBA_8888);
        ASSERT_EQ(0, err);

        ANativeWindow_Buffer window_buffer;
        [[maybe_unused]] auto ret = ANativeWindow_lock(window, &window_buffer, 0);
        ASSERT_EQ(0, ret);

        uint8_t* dst_data = reinterpret_cast<uint8_t*>(window_buffer.bits);
        if (dst_data != nullptr) {
            memset(dst_data, 0xFF, width * height * 2);
            for (int i = 1; i < (width * height * 2); i += 1) {
                *(dst_data + i) = 0x00;
            }
        }

        ANativeWindow_unlockAndPost(window);

        carWindowService->showWindow(displayId);
    }

    void SetUpRvcam() {
        /** Initialization */
        rvcam_init_t init_param = {0, 1, "rvcam_rvc", {0}};
        int ret = rvcam_initialize(&init_param);
        ASSERT_EQ(OK, ret);

        hndl_ = rvcam_open(0);
        ASSERT_NE(nullptr, hndl_);

        rvcam_param_value_t param_value;
        param_value.buf_mode = RVCAM_BUFFER_MODE_EXTERNAL;
        ret = rvcam_s_param(hndl_, RVCAM_PARAM_BUFFER_MODE, &param_value);

        FrameBufferInfo info = {
                .owner = FrameBufferOwner::kGralloc,
                .width = CAPTURE_IMAGE_WIDTH,
                .height = CAPTURE_IMAGE_HEIGHT,
                .format = PixelFormat(uint32_t(FourccFormat::kFormatNV16)),
                .flags = (uint64_t)FrameBufferUsage::kHwCameraWrite |
                        (uint64_t)FrameBufferUsage::kSwWriteOften |
                        (uint64_t)FrameBufferUsage::kSwReadOften,
        };

        for (int i = 0; i < buffer_count_; i++) {
            FrameBuffer* b = nullptr;
            [[maybe_unused]] auto ret = allocator_.Allocate(info, &b);
            ASSERT_EQ(OK, ret);
            ASSERT_NE(nullptr, b);
            buffers_[i] = std::move(std::unique_ptr<FrameBuffer>(b));
            ASSERT_NE(nullptr, buffers_[i].get());
        }

        rvcam_buffers_t buffers;

        memset(&buffers, 0, sizeof(buffers));
        buffers.color_fmt = RVCAM_FMT_NV16;
        buffers.n_buffers = buffer_count_;
        buffers.buffers =
                reinterpret_cast<rvcam_buffer_t*>(calloc(sizeof(rvcam_buffer_t), buffer_count_));
        ASSERT_NE(nullptr, buffers.buffers);

        for (int i = 0; i < buffer_count_; i++) {
            buffers.buffers[i].cookies = ((uint64_t)(&buffers.buffers[i]) & ~(0xFULL)) | i;
            buffers.buffers[i].n_planes = 1;
            for (int j = 0; j < RVCAM_MAX_NUM_PLANES; j++) {
                buffers.buffers[i].planes[j] = {CAPTURE_IMAGE_WIDTH,
                                                CAPTURE_IMAGE_HEIGHT,
                                                CAPTURE_IMAGE_WIDTH,
                                                CAPTURE_IMAGE_WIDTH * CAPTURE_IMAGE_HEIGHT * 2,
                                                0,
                                                -1};
            }
            auto hndl = reinterpret_cast<GrallocFrameBuffer*>(buffers_[i].get())->GetNativeHandle();
            buffers.buffers[i].planes[0].size = buffers_[i]->size();
            auto addr = buffers_[i]->Map();
            LOG_INFO("rvcam_hidl", "Map %d", i);
            memset(addr, 0x00, buffers_[i]->size());
            buffers_[i]->UnMap();
            LOG_INFO("rvcam_hidl", "UnMap %d", i);
            buffers.buffers[i].planes[0].fd = (hndl->data[0]);
        }

        LOG_INFO("rvcam_hidl", "s_buffers");
        ret = rvcam_s_buffers(hndl_, &buffers);
        ASSERT_EQ(OK, ret);

        if (buffers.buffers) free(buffers.buffers);

        LOG_INFO("rvcam_hidl", "s_param");
        rvcam_stream_event_cb_info_t data;
        Callback<void(rvcam_hndl_t, rvcam_hndl_t, rvcam_event_t, rvcam_event_payload_t*)>::func =
                std::bind(&RvcamApiSample::EventCallback, this, std::placeholders::_1,
                          std::placeholders::_2, std::placeholders::_3, std::placeholders::_4);
        data.cb = static_cast<rvcam_stream_event_cb_t>(
                Callback<void(rvcam_hndl_t, rvcam_hndl_t, rvcam_event_t,
                              rvcam_event_payload_t*)>::callback);
        param_value.ptr_value = reinterpret_cast<void*>(&data);
        ret = rvcam_s_param(hndl_, RVCAM_PARAM_EVENT_CB, &param_value);
        ASSERT_EQ(OK, ret);

        LOG_INFO("rvcam_hidl", "start");
        ret = rvcam_start(hndl_);
        ASSERT_EQ(OK, ret);
    }

    void SetUpThread() {
        thread0.start([&]() mutable -> void {
            running_ = true;

            SetUpDisplay();
            SetUpRvcam();

            while (running_) {
                ImageBuffer src_{};
                ImageBuffer dst_{};

                src_.fd = -1;
                src_.width = CAPTURE_IMAGE_WIDTH;
                src_.height = CAPTURE_IMAGE_HEIGHT;
                src_.wstride = CAPTURE_IMAGE_WIDTH;
                src_.hstride = CAPTURE_IMAGE_HEIGHT;
                src_.format = V4L2_PIX_FMT_NV16;
                dst_.fd = -1;
                dst_.width = DISPLAY_IMAGE_WIDTH;
                dst_.height = DISPLAY_IMAGE_HEIGHT;
                dst_.wstride = DISPLAY_IMAGE_WIDTH;
                dst_.hstride = DISPLAY_IMAGE_HEIGHT;
                dst_.format = V4L2_PIX_FMT_RGBA32;
                std::unique_lock<std::mutex> lk(mRvcamBufferLock);

                if (!mRvcamBufferReadyCond.wait_for(lk, std::chrono::milliseconds(100), [this] {
                        return !mRvcamBufferIndexes.empty() || !running_;
                    })) {
                    LOG_ERROR("rvcam_hidl", "RVCAM wait buf ready failed for /dev/video0");
                    continue;
                }

                if (!running_) {
                    LOG_ERROR("rvcam_hidl", "Exit thread");
                    break;
                }

                rvcam_frame_info_t info0{};
                auto idx = mRvcamBufferIndexes.front();
                mRvcamBufferIndexes.pop_front();
                lk.unlock();

                std::unique_lock<std::mutex> lck(mRvcamBufferLock);
                info0.idx = idx;
                auto ret = rvcam_get_frame(hndl_, &info0, 0, 0);
                if (ret != OK) {
                    LOG_ERROR("rvcam_hidl", "get frame failed for id %" PRIx64 "\n", info0.idx);
                } else {
                    idx = info0.idx & 0xF;
                    ANativeWindow_Buffer window_buffer;
                    ret = ANativeWindow_lock(window, &window_buffer, nullptr);
                    if (0 != ret) {
                        LOG_INFO("rvcam_hidl", "Unable to lock buffer for %" PRIx64 "", idx);
                        lck.unlock();
                        continue;
                    }

                    uint8_t* dst_data = reinterpret_cast<uint8_t*>(window_buffer.bits);
                    LOG_INFO("rvcam_hidl", "Map %" PRIx64 "", idx);
                    src_.vir_addr = buffers_[idx]->Map();
                    if (src_.vir_addr == nullptr) {
                        memset(dst_data, 0xF0, DISPLAY_IMAGE_WIDTH * DISPLAY_IMAGE_HEIGHT * 4);
                        ANativeWindow_unlockAndPost(window);
                        ret = rvcam_release_frame(hndl_, info0.idx);
                        if (ret != OK) {
                            LOG_ERROR("rvcam_hidl", "rel frame idx %" PRIx64 " failed %d", idx,
                                      ret);
                        }
                        lck.unlock();
                        continue;
                    }
                    dst_.vir_addr = dst_data;
                    LOG_INFO("rvcam_hidl", "Mapped %" PRIx64 " src vs dst : %p %p", idx,
                             src_.vir_addr, dst_.vir_addr);

                    opt_.cvtcolor(src_, dst_, V4L2_PIX_FMT_NV16, V4L2_PIX_FMT_RGBA32, 0);
                    buffers_[idx]->UnMap();
                    LOG_INFO("rvcam_hidl", "UnMap %" PRIx64 "", idx);
                    ret = rvcam_release_frame(hndl_, info0.idx);
                    if (ret != OK) {
                        LOG_ERROR("rvcam_hidl", "rel frame idx %" PRIx64 " failed %d", idx, ret);
                    }

                    ANativeWindow_unlockAndPost(window);
                    lck.unlock();
                }
            }
            TearDownDisplay();
            TearDownRvCam();
        });
    }

    void SetUp() {
        LOG_INFO("rvcam_hidl", "SetUp");
        SetUpThread();
    }

    void TearDown() {
        LOG_INFO("rvcam_hidl", "TearDown");
        TearDownThread();
    }

    void TearDownDisplay() {
        carWindowService->hideWindow(displayId);
        ANativeWindow_release(window);
        gfxBufferProducer->disconnect(ConnectionType::CPU);
        surfaceHolder = nullptr;
        gfxBufferProducer = nullptr;
        carWindowService = nullptr;
    }

    void TearDownThread() {
        {
            std::unique_lock<std::mutex> lk(mRvcamBufferLock);
            running_ = false;
            mRvcamBufferReadyCond.notify_one();
        }

        if (thread0.joinable()) thread0.join();

        {
            std::unique_lock<std::mutex> lk(mRvcamBufferLock);
            mRvcamBufferIndexes.clear();
            for (int i = 0; i < buffer_count_; i++) {
                buffers_[i].reset();
            }
        }
    }

    void TearDownRvCam() {
        int ret = rvcam_stop(hndl_);
        ASSERT_EQ(OK, ret);

        rvcam_close(hndl_);

        ret = rvcam_uninitialize();
        ASSERT_EQ(OK, ret);
    }

private:
    int displayId = 0;
    std::shared_ptr<ICarDisplayProxy> carWindowService{nullptr};
    android::sp<android::hardware::graphics::bufferqueue::V2_0::IGraphicBufferProducer>
            gfxBufferProducer;
    android::SurfaceHolderUniquePtr surfaceHolder = {nullptr, nullptr};
    ANativeWindow* window{nullptr};
    GrallocFrameBufferAllocator allocator_{};
    int buffer_count_ = 3;
    std::array<std::unique_ptr<FrameBuffer>, 3> buffers_{nullptr};
    rvcam_hndl_t hndl_;
    ImageOperator<RgaImageOperator> opt_;
    std::mutex lock_;
    std::mutex mRvcamBufferLock;
    std::condition_variable mRvcamBufferReadyCond;
    std::deque<uint32_t> mRvcamBufferIndexes{};
    Thread thread0{};
    bool running_ = false;
};

}  // namespace rvcam
}  // namespace rockchip

rockchip::rvcam::RvcamApiSample sample;

static void signal_handler(int sig) {
    LOG(ERROR) << "Clean up and exit while handling signal " << sig;
    sample.TearDown();
    exit(EXIT_FAILURE);
}

static int RegisterSignalHandlers(void) {
    struct sigaction sigint {};
    struct sigaction sigterm {};
    int ret;

    ret = sigaction(SIGINT, NULL, &sigint);
    if (ret < 0) return -errno;

    ret = sigaction(SIGTERM, NULL, &sigterm);
    if (ret < 0) return -errno;

    if (!sigint.sa_sigaction) signal(SIGINT, signal_handler);
    if (!sigterm.sa_sigaction) signal(SIGTERM, signal_handler);

    return 0;
}

int main(int /* argc */, char** /* argv */) {
    int count = 0;

    RegisterSignalHandlers();
    sample.SetUp();
    while (count++ < 3600) sleep(1);
    sample.TearDown();
    return 0;
}
