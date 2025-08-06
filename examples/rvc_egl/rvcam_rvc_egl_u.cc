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
#include "rvc_render.h"
#include "rvc_shader.h"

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
#include <sync/sync.h>
#include <system/window.h>
#include <ui/DisplayMode.h>
#include <ui/DisplayState.h>
#include <ui/Rotation.h>
#include <utils/SystemClock.h>
#include <vndk/hardware_buffer.h>

#include <errno.h>
#include <stdint.h>
#include <string.h>
#include <unistd.h>

#include <atomic>

#define CAPTURE_IMAGE_WIDTH 1920
#define CAPTURE_IMAGE_HEIGHT 1440
#define CAPTURE_IMAGE_FORMAT V4L2_PIX_FMT_NV16
#define CAMERA_NUM 4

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

class RvcamApiSample {
public:
    RvcamApiSample() { android_fdsan_set_error_level(ANDROID_FDSAN_ERROR_LEVEL_WARN_ALWAYS); }
    virtual ~RvcamApiSample() = default;

    void SetUpRvcam(int id) {
        LOG_INFO("rvcam_test", "Initializing camera %d", id);
        id_ = id;

        rvcam_init_t init_param = {0, 1, "rvcam_rvc", 3000, {0}};
        int ret = rvcam_initialize(&init_param);
        ASSERT_EQ(OK, ret);

        hndl_ = rvcam_open(id);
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
            LOG_INFO("rvcam_test", "Map %d", i);
            memset(addr, 0x00, buffers_[i]->size());
            buffers_[i]->UnMap();
            LOG_INFO("rvcam_test", "UnMap %d", i);
            buffers.buffers[i].planes[0].fd = (hndl->data[0]);
        }

        LOG_INFO("rvcam_test", "s_buffers");
        ret = rvcam_s_buffers(hndl_, &buffers);
        ASSERT_EQ(OK, ret);

        if (buffers.buffers) free(buffers.buffers);

        LOG_INFO("rvcam_test", "start");
        ret = rvcam_start(hndl_);
        ASSERT_EQ(OK, ret);

        thread0.start([&]() mutable -> void {
            running_ = true;
            while (running_) {
                rvcam_frame_info_t info0{};
                auto ret = rvcam_get_frame(hndl_, &info0, 100, 0);
                if (ret != OK) {
                    LOG_ERROR("rvcam_test", "camera %d get frame failed", id_);
                } else {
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

                    auto idx = info0.idx & 0xF;
                    src_.vir_addr = buffers_[idx]->Map();
                    {
                        int current_write = write_buffer_.load();
                        rgba_buffer_[current_write].resize(DISPLAY_IMAGE_WIDTH *
                                                                   DISPLAY_IMAGE_HEIGHT * 4,
                                                           0);
                        dst_.vir_addr = rgba_buffer_[current_write].data();
                        opt_.cvtcolor(src_, dst_, V4L2_PIX_FMT_NV16, V4L2_PIX_FMT_RGBA32, 0);

                        int next_write = (current_write + 1) % 2;
                        write_buffer_.store(next_write);
                    }
                    buffers_[idx]->UnMap();

                    ret = rvcam_release_frame(hndl_, info0.idx);
                    if (ret != OK) {
                        LOG_ERROR("rvcam_test", "rel frame idx %" PRIx64 " failed %d", info0.idx,
                                  ret);
                    }
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
        });
    }

    void TearDownRvCam() {
        LOG_INFO("rvcam_test", "cam %d TearDownRvCam", id_);

        running_ = false;
        if (thread0.joinable()) thread0.join();

        for (int i = 0; i < buffer_count_; i++) {
            buffers_[i].reset();
        }

        int ret = rvcam_stop(hndl_);
        ASSERT_EQ(OK, ret);

        rvcam_close(hndl_);
    }

    void getNewFrame() {
        glBindTexture(GL_TEXTURE_2D, tex_id_);
        {
            int current_write = write_buffer_.load();
            int read_index = (current_write + 1) % 2;

            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, CAPTURE_IMAGE_WIDTH, DISPLAY_IMAGE_HEIGHT, 0,
                         GL_RGBA, GL_UNSIGNED_BYTE, rgba_buffer_[read_index].data());
        }
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    }

    void InitTexture() {
        glGenTextures(1, &tex_id_);
        glBindTexture(GL_TEXTURE_2D, tex_id_);
        LOG_INFO("rvcam_test", "camera %d tex id %d", id_, tex_id_);
    }

    GLuint GetTextureId() const { return tex_id_; }

private:
    int id_ = -1;
    GrallocFrameBufferAllocator allocator_{};
    int buffer_count_ = 4;
    std::array<std::unique_ptr<FrameBuffer>, 4> buffers_{nullptr};
    rvcam_hndl_t hndl_;
    ImageOperator<RgaImageOperator> opt_;
    Thread thread0{};
    bool running_ = false;
    std::vector<uint8_t> rgba_buffer_[2]{};
    std::atomic<int> write_buffer_{0};
    GLuint tex_id_;
};

class RvcDisplaySample {
public:
    RvcDisplaySample() = default;
    ~RvcDisplaySample() = default;

    void SetUpDisplay() {
        const std::string displayServiceInstanceName = std::string(ICarDisplayProxy::descriptor) +
                std::string(kDisplayServiceInstanceName);
        carWindowService = ICarDisplayProxy::fromBinder(::ndk::SpAIBinder(
                AServiceManager_waitForService(displayServiceInstanceName.data())));
        ASSERT_NE(nullptr, carWindowService.get());

        uint32_t width;
        uint32_t height;
        auto status = carWindowService->getDisplayInfo(displayId, &desc);
        ASSERT_EQ(status.isOk(), true);

        width = desc.width;
        height = desc.height;
        if (desc.orientation != Rotation::ROTATION_0 &&
            desc.orientation != Rotation::ROTATION_180) {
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

    void TearDownDisplay() {
        running = false;
        if (egl_thread.joinable()) egl_thread.join();

        carWindowService->hideWindow(displayId);
        ANativeWindow_release(window);
        gfxBufferProducer->disconnect(ConnectionType::CPU);
        surfaceHolder = nullptr;
        gfxBufferProducer = nullptr;
        carWindowService = nullptr;
    }

    void SetUp() {
        SetUpDisplay();
        for (int i = 0; i < CAMERA_NUM; ++i) {
            cameras_[i].SetUpRvcam(i);
        }
        SetUpEglThread();
    }

    void TearDown() {
        TearDownDisplay();
        for (int i = 0; i < CAMERA_NUM; ++i) {
            cameras_[i].TearDownRvCam();
        }
    }

    void SetUpEglThread() {
        egl_thread.start([&]() mutable -> void {
            running = true;

            if (!prepareGL()) {
                LOG_ERROR("rvcam_test", "prepareGL failed");
                return;
            }

            GLuint program = buildShaderProgram(vtxShader_simpleTexture, pixShader_simpleTexture,
                                                "simpleTexture");
            if (!program) {
                LOG_ERROR("rvcam_test", "buildShaderProgram failed");
                return;
            }

            for (int i = 0; i < CAMERA_NUM; ++i) {
                cameras_[i].InitTexture();
            }

            while (running) {
                ANativeWindowBuffer* window_buffer = nullptr;
                int window_fence = -1;
                ANativeWindow_dequeueBuffer(window, &window_buffer, &window_fence);
                if (!window_buffer) {
                    LOG_ERROR("rvcam_test", "dequeueBuffer failed");
                    continue;
                }

                if (window_fence >= 0) {
                    int ret = sync_wait(window_fence, 300);
                    close(window_fence);
                    window_fence = -1;
                    if (ret) {
                        LOG_ERROR("rvcam_test", "wait for dequeue buffer fence failed");
                        continue;
                    }
                }

                if (!attachRenderTarget(window_buffer, desc)) {
                    LOG_ERROR("rvcam_test", "attachRenderTarget failed");
                    continue;
                }

                struct Quad {
                    GLfloat pos[12];
                    GLfloat uv[8];
                };
                static const Quad quads[4] = {{{-1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, -1.0f, 1.0f,
                                                0.0f, 0.0f, 1.0f, 0.0f},
                                               {0.0f, 1.0f, 1.0f, 1.0f, 0.0f, 0.0f, 1.0f, 0.0f}},
                                              {{0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f,
                                                0.0f, 1.0f, 1.0f, 0.0f},
                                               {0.0f, 1.0f, 1.0f, 1.0f, 0.0f, 0.0f, 1.0f, 0.0f}},
                                              {{-1.0f, -1.0f, 0.0f, 0.0f, -1.0f, 0.0f, -1.0f, 0.0f,
                                                0.0f, 0.0f, 0.0f, 0.0f},
                                               {0.0f, 1.0f, 1.0f, 1.0f, 0.0f, 0.0f, 1.0f, 0.0f}},
                                              {{0.0f, -1.0f, 0.0f, 1.0f, -1.0f, 0.0f, 0.0f, 0.0f,
                                                0.0f, 1.0f, 0.0f, 0.0f},
                                               {0.0f, 1.0f, 1.0f, 1.0f, 0.0f, 0.0f, 1.0f, 0.0f}}};

                glUseProgram(program);
                GLint locCameraMat = glGetUniformLocation(program, "cameraMat");
                if (locCameraMat >= 0) {
                    GLfloat cameraMat[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
                    glUniformMatrix4fv(locCameraMat, 1, GL_FALSE, cameraMat);
                }

                for (int i = 0; i < CAMERA_NUM; ++i) {
                    cameras_[i].getNewFrame();
                }

                for (int i = 0; i < CAMERA_NUM; ++i) {
                    GLuint texId = cameras_[i].GetTextureId();
                    glActiveTexture(GL_TEXTURE0);
                    glBindTexture(GL_TEXTURE_2D, texId);
                    GLint locTex = glGetUniformLocation(program, "tex");
                    glUniform1i(locTex, 0);

                    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 0, quads[i].pos);
                    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 0, quads[i].uv);
                    glEnableVertexAttribArray(0);
                    glEnableVertexAttribArray(1);

                    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);

                    glDisableVertexAttribArray(0);
                    glDisableVertexAttribArray(1);
                }

                ANativeWindow_queueBuffer(window, window_buffer, -1);

                detachRenderTarget();

                glFinish();
                detachRenderTarget();

                static bool is_dump = false;
                if (!is_dump) {
                    LOG_INFO("rvcam_test", "first frame start time %lld ms",
                             ::android::elapsedRealtime());
                    is_dump = true;
                }
            }
        });
    }

private:
    std::array<RvcamApiSample, CAMERA_NUM> cameras_;
    int displayId = 0;
    std::shared_ptr<ICarDisplayProxy> carWindowService{nullptr};
    android::sp<android::hardware::graphics::bufferqueue::V2_0::IGraphicBufferProducer>
            gfxBufferProducer;
    android::SurfaceHolderUniquePtr surfaceHolder = {nullptr, nullptr};
    ANativeWindow* window{nullptr};
    DisplayDesc desc{};
    Thread egl_thread{};
    bool running = false;
};

}  // namespace rvcam
}  // namespace rockchip

rockchip::rvcam::RvcDisplaySample sample;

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
