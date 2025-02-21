/*
 *
 * Copyright (C) 2019-2024 Rockchip Electronics Co., Ltd. All Rights Reserved.
 *
 * This source code is protected under international copyright law.  All rights
 * reserved and protected by the copyright holders.
 * This file is confidential and only available to authorized individuals with the
 * permission of the copyright holders.  If you encounter this file and do not have
 * permission, please contact the copyright holders and delete this file.
 *
 */
#include <rvcam/base/io_thread.h>
#include <rvcam/base/log.h>
#include <rvcam/v4l2/v4l2_sub_device.h>
#include <rvcam/v4l2/v4l2_video_device.h>

#include <errno.h>
#include <stdint.h>
#include <string.h>
#include <signal.h>
#include <unistd.h>

#include <iostream>
#include <memory>
#include <vector>

#include <linux/rk-isp1-config.h>
#include <linux/rk-isp2-config.h>

namespace rockchip {
namespace rvcam {

#define ASSERT_NE(a, b) \
    do {                \
        assert(a != b); \
    } while (0)

#define ASSERT_EQ(a, b) \
    do {                \
        assert(a == b); \
    } while (0)

#define CAPTURE_IMAGE_WIDTH 1920
#define CAPTURE_IMAGE_HEIGHT 1080
#define CAPTURE_IMAGE_FORMAT V4L2_PIX_FMT_SBGGR12

#define ENABLE_ISP_RX 1
#define MONITOR_ISP_PARAMS 1
#define USE_SINGLE_CAMERA 0
#define SUPPORT_SUBDEV_CAP 0
#define POLL_BEFORE_STREAMON 0

class CameraRawStreamWrapper {
public:
    CameraRawStreamWrapper(std::string tx_video_path, std::string rx_video_path,
                           std::string isp_subdev_path, std::string isp_param_path) {
        tx_video_dev_ = std::make_unique<V4l2VideoDevice>(tx_video_path);
        rx_video_dev_ = std::make_unique<V4l2VideoDevice>(rx_video_path);
        isp_sub_dev_ = std::make_unique<V4l2SubDevice>(isp_subdev_path);
#if MONITOR_ISP_PARAMS
        isp_param_dev_ = std::make_unique<V4l2VideoDevice>(isp_param_path);
#else
        (void)isp_param_path;
#endif
    }
    ~CameraRawStreamWrapper() {
        streamOff();
        stop();
        tearDown();
    }

    void setup() {
        auto err = tx_video_dev_->Open(false);
        ASSERT_EQ(OK, err);

#if ENABLE_ISP_RX
        err = rx_video_dev_->Open(false);
        ASSERT_EQ(OK, err);

        err = isp_sub_dev_->Open(false);
        ASSERT_EQ(OK, err);
#endif

#if MONITOR_ISP_PARAMS
        err = isp_param_dev_->Open(false);
        ASSERT_EQ(OK, err);
#endif

#if ENABLE_ISP_RX
        err = rx_video_dev_->QueryCap();
        ASSERT_EQ(OK, err);

#if SUPPORT_SUBDEV_CAP
        err = isp_sub_dev_->QueryCap();
        ASSERT_EQ(OK, err);
#endif
#endif

#if MONITOR_ISP_PARAMS
        err = isp_param_dev_->QueryCap();
        ASSERT_EQ(OK, err);
#endif

#if POLL_BEFORE_STREAMON
#if MONITOR_ISP_PARAMS
        io_thread_.AddHandler(
                isp_param_dev_->Fd(),
                [&](int fd, uint32_t events) mutable -> void {
                    LOG_ERROR("rvcam_v4l2", "Epoll handling isp_param_dev_ fd(%d) events(%x)", fd,
                              events);
                    V4l2Event ev;
                    auto err = isp_param_dev_->DequeEvent(ev);
                    LOG_INFO("rvcam_v4l2", "isp_param_dev_ event(%d) err(%d)", ev.type, err);
                    if (ev.type == CIFISP_V4L2_EVENT_STREAM_START) {
                        streamOn();
                    } else if (ev.type == CIFISP_V4L2_EVENT_STREAM_STOP) {
                        streamOff();
                    }
                },
                EPOLLIN | EPOLLPRI);
#endif
        io_thread_.AddHandler(
                tx_video_dev_->Fd(),
                [&](int fd, uint32_t events) mutable -> void {
                    LOG_ERROR("rvcam_v4l2", "Epoll handling tx_video_dev_ fd(%d) events(%x)", fd,
                              events);
                    auto buf0 = tx_video_dev_->DequeBuffer();
                    if (buf0 != nullptr) {
#if ENABLE_ISP_RX
                        auto buf1 = rx_video_dev_->GetBuffer();
                        if (buf1 != nullptr) {
                            buf1->SetDmaFd(dup(buf0->GetDmaFd()));
                            rx_video_dev_->QueueBuffer(std::move(buf1));
                            struct isp2x_csi_trigger tg = {
                                    .sof_timestamp = 0,
                                    .frame_timestamp = 0,
                                    .frame_id = buf0->GetSeqence(),
                                    .times = 1,
                                    .mode = T_START_X1,
                            };
                            tg.sof_timestamp = buf0->GetTimestamp();
                            tg.frame_timestamp = buf0->GetTimestamp();
                            isp_sub_dev_->IoCtl(RKISP_CMD_TRIGGER_READ_BACK, &tg);
                            std::lock_guard<decltype(lock_)> lg(lock_);
                            queue_.push_back(std::move(buf0));
                        } else {
                            tx_video_dev_->QueueBuffer(std::move(buf0));
                        }
#else
                        tx_video_dev_->QueueBuffer(std::move(buf0));
#endif
                    }
                },
                EPOLLIN | EPOLLPRI);
#if ENABLE_ISP_RX
        io_thread_.AddHandler(
                rx_video_dev_->Fd(),
                [&](int fd, uint32_t events) mutable -> void {
                    LOG_ERROR("rvcam_v4l2", "Epoll handling rx_video_dev_ fd(%d) events(%x)", fd,
                              events);
                    auto buf1 = rx_video_dev_->DequeBuffer();
                    if (buf1 != nullptr) {
                        std::lock_guard<decltype(lock_)> lg(lock_);
                        if (!queue_.empty()) {
                            auto buf0 = std::move(queue_[0]);
                            queue_.erase(queue_.begin());
                            tx_video_dev_->QueueBuffer(std::move(buf0));
                        }
                        rx_video_dev_->ReturnBuffer(std::move(buf1));
                    }
                },
                EPOLLOUT | EPOLLPRI);
#endif
#endif

        int cnt = tx_video_dev_->ReqBuffer(0);
        ASSERT_EQ(0, cnt);

        err = tx_video_dev_->SetFormat(CAPTURE_IMAGE_WIDTH, CAPTURE_IMAGE_HEIGHT,
                                       CAPTURE_IMAGE_FORMAT);
        ASSERT_EQ(OK, err);

        cnt = tx_video_dev_->ReqBuffer(4);
        ASSERT_EQ(4, cnt);

        err = tx_video_dev_->QueryBuffer();
        ASSERT_EQ(OK, err);

        err = tx_video_dev_->ExportBuffers();
        ASSERT_EQ(OK, err);

#if ENABLE_ISP_RX
        cnt = rx_video_dev_->ReqBuffer(0, V4L2_MEMORY_DMABUF);
        ASSERT_EQ(0, cnt);

        err = rx_video_dev_->SetFormat(CAPTURE_IMAGE_WIDTH, CAPTURE_IMAGE_HEIGHT,
                                       CAPTURE_IMAGE_FORMAT);
        ASSERT_EQ(OK, err);

        cnt = rx_video_dev_->ReqBuffer(4, V4L2_MEMORY_DMABUF);
        ASSERT_EQ(4, cnt);

        err = rx_video_dev_->QueryBuffer();
        ASSERT_EQ(OK, err);
#endif
    }

    void start() {
#if MONITOR_ISP_PARAMS
        V4l2EventSubscription sub{};
        sub.type = CIFISP_V4L2_EVENT_STREAM_START;
        isp_param_dev_->SubscribeEvent(sub);
        sub.type = CIFISP_V4L2_EVENT_STREAM_STOP;
        isp_param_dev_->SubscribeEvent(sub);
#endif
        io_thread_.SetTimeout(2000);
#if !POLL_BEFORE_STREAMON
#if MONITOR_ISP_PARAMS
        io_thread_.AddHandler(
                isp_param_dev_->Fd(),
                [&](int fd, uint32_t events) mutable -> void {
                    LOG_ERROR("rvcam_v4l2", "Epoll handling isp_param_dev_ fd(%d) events(%x)", fd,
                              events);
                    V4l2Event ev;
                    auto err = isp_param_dev_->DequeEvent(ev);
                    LOG_INFO("rvcam_v4l2", "isp_param_dev_ event(%d) err(%d)", ev.type, err);
                    if (ev.type == CIFISP_V4L2_EVENT_STREAM_START) {
                        streamOn();
                    } else if (ev.type == CIFISP_V4L2_EVENT_STREAM_STOP) {
                        streamOff();
                    }
                },
                EPOLLIN | EPOLLPRI);
#endif
#endif

        io_thread_.Start();
    }

    void stop() {
#if MONITOR_ISP_PARAMS
        V4l2EventSubscription sub{};
        sub.type = CIFISP_V4L2_EVENT_STREAM_START;
        isp_param_dev_->UnSubscribeEvent(sub);
        sub.type = CIFISP_V4L2_EVENT_STREAM_STOP;
        isp_param_dev_->UnSubscribeEvent(sub);
#endif

        io_thread_.Stop();
    }

    void streamOn() {
        do {
            auto buf0 = tx_video_dev_->GetBuffer();
            if (buf0 == nullptr) {
                break;
            }
            tx_video_dev_->QueueBuffer(std::move(buf0));
        } while (true);
        auto err = tx_video_dev_->StreamOn();
        ASSERT_EQ(OK, err);
        (void)err;
#if ENABLE_ISP_RX
        err = rx_video_dev_->StreamOn();
        ASSERT_EQ(OK, err);
#endif
        io_thread_.AddHandler(
                tx_video_dev_->Fd(),
                [&](int fd, uint32_t events) mutable -> void {
                    LOG_ERROR("rvcam_v4l2", "Epoll handling tx_video_dev_ fd(%d) events(%x)", fd,
                              events);
                    auto buf0 = tx_video_dev_->DequeBuffer();
                    if (buf0 != nullptr) {
#if ENABLE_ISP_RX
                        auto buf1 = rx_video_dev_->GetBuffer();
                        if (buf1 != nullptr) {
                            buf1->SetDmaFd(dup(buf0->GetDmaFd()));
                            rx_video_dev_->QueueBuffer(std::move(buf1));
                            struct isp2x_csi_trigger tg = {
                                    .sof_timestamp = 0,
                                    .frame_timestamp = 0,
                                    .frame_id = buf0->GetSequence(),
                                    .times = 1,
                                    .mode = T_START_X1,
                            };
                            tg.sof_timestamp = buf0->GetTimestamp();
                            tg.frame_timestamp = buf0->GetTimestamp();
                            isp_sub_dev_->IoCtl(RKISP_CMD_TRIGGER_READ_BACK, &tg);
                            std::lock_guard<decltype(lock_)> lg(lock_);
                            queue_.push_back(std::move(buf0));
                        } else {
                            tx_video_dev_->QueueBuffer(std::move(buf0));
                        }
#else
                        tx_video_dev_->QueueBuffer(std::move(buf0));
#endif
                    }
                },
                EPOLLIN | EPOLLPRI);
#if ENABLE_ISP_RX
        io_thread_.AddHandler(
                rx_video_dev_->Fd(),
                [&](int fd, uint32_t events) mutable -> void {
                    LOG_ERROR("rvcam_v4l2", "Epoll handling rx_video_dev_ fd(%d) events(%x)", fd,
                              events);
                    auto buf1 = rx_video_dev_->DequeBuffer();
                    if (buf1 != nullptr) {
                        std::lock_guard<decltype(lock_)> lg(lock_);
                        if (!queue_.empty()) {
                            auto buf0 = std::move(queue_[0]);
                            queue_.erase(queue_.begin());
                            tx_video_dev_->QueueBuffer(std::move(buf0));
                        }
                        rx_video_dev_->ReturnBuffer(std::move(buf1));
                    }
                },
                EPOLLOUT | EPOLLPRI);
#endif
    }

    void streamOff() {
        auto err = tx_video_dev_->StreamOff();
        ASSERT_EQ(OK, err);
        (void)err;

#if ENABLE_ISP_RX
        err = rx_video_dev_->StreamOff();
        ASSERT_EQ(OK, err);
#endif
    }

    void tearDown() {
        tx_video_dev_->Close();
#if ENABLE_ISP_RX
        rx_video_dev_->Close();
        isp_sub_dev_->Close();
#endif
#if MONITOR_ISP_PARAMS
        isp_param_dev_->Close();
#endif
    }

private:
    std::unique_ptr<V4l2VideoDevice> tx_video_dev_;
    std::unique_ptr<V4l2VideoDevice> rx_video_dev_;
    std::unique_ptr<V4l2SubDevice> isp_sub_dev_;
#if MONITOR_ISP_PARAMS
    std::unique_ptr<V4l2VideoDevice> isp_param_dev_;
#endif
    IoThread io_thread_;
    std::mutex lock_;
    std::vector<std::unique_ptr<V4l2Buffer>> queue_;
};

}  // namespace rvcam
}  // namespace rockchip

using ::rockchip::rvcam::CameraRawStreamWrapper;
using ::rockchip::rvcam::IoThread;
using ::rockchip::rvcam::V4l2Buffer;
using ::rockchip::rvcam::V4l2SubDevice;
using ::rockchip::rvcam::V4l2VideoDevice;

struct sigaction sa;
std::unique_ptr<CameraRawStreamWrapper> camera0;
std::unique_ptr<CameraRawStreamWrapper> camera1;
std::unique_ptr<CameraRawStreamWrapper> camera2;
std::unique_ptr<CameraRawStreamWrapper> camera3;
bool running = true;
void signal_handler(int signal) {
    std::cout << "Caught signal " << signal << std::endl;
    running = false;
    exit(EXIT_SUCCESS);
}

int main(int /* argc */, char** /* argv */) {
    sa.sa_handler = signal_handler;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = 0;

    if (sigaction(SIGINT, &sa, NULL) == -1 || sigaction(SIGTERM, &sa, NULL) == -1 ||
        sigaction(SIGQUIT, &sa, NULL) == -1) {
        std::cerr << "Failed to install signal handler" << std::endl;
        return EXIT_FAILURE;
    }

    // Makesure link TX and RX before streaming
#if 0
    media-ctl -l '"rkisp_rawrd2_s":0 -> "rkisp-isp-subdev":0[1]' -d /dev/media1
    media-ctl -l '"rkisp_rawrd2_s":0 -> "rkisp-isp-subdev":0[1]' -d /dev/media2
    media-ctl -l '"rkisp_rawrd2_s":0 -> "rkisp-isp-subdev":0[1]' -d /dev/media3
    media-ctl -l '"rkisp_rawrd2_s":0 -> "rkisp-isp-subdev":0[1]' -d /dev/media4
    echo 5 > /sys/module/videobuf2_v4l2/parameters/debug
    echo 5 > /sys/module/videobuf2_common/parameters/debug
    echo 5 > /sys/module/video_rkisp/parameters/debug
    echo 5 > /sys/module/video_rkcif/parameters/debug
    v4l2-ctl -d /dev/video0 --set-fmt-video=width=1920,height=1080,pixelformat=NV12 --stream-mmap=4 --stream-to=/data/1.yuv --stream-count=1 --stream-skip=1000000
    v4l2-ctl -d /dev/video5 --set-fmt-video=width=1920,height=1080,pixelformat=NV12 --stream-mmap=4 --stream-to=/data/1.yuv --stream-count=1 --stream-skip=1000000
    v4l2-ctl -d /dev/video15 --set-fmt-video=width=1920,height=1080,pixelformat=NV12 --stream-mmap=4 --stream-to=/data/1.yuv --stream-count=1 --stream-skip=1000000
    v4l2-ctl -d /dev/video17 --set-fmt-video=width=1920,height=1080,pixelformat=BG12 --stream-mmap=4 --stream-to=/data/1.yuv --stream-count=1 --stream-skip=1000000
#endif

    // media-ctl -l '"rkisp_rawrd2_s":0 -> "rkisp-isp-subdev":0[1]' -d /dev/media2
    camera0 = std::make_unique<CameraRawStreamWrapper>("/dev/video0", "/dev/video12",
                                                       "dev/v4l-subdev3", "/dev/video14");
#if !USE_SINGLE_CAMERA
    // media-ctl -l '"rkisp_rawrd2_s":0 -> "rkisp-isp-subdev":0[1]' -d /dev/media3
    camera1 = std::make_unique<CameraRawStreamWrapper>("/dev/video1", "/dev/video22",
                                                       "dev/v4l-subdev7", "/dev/video24");
    // media-ctl -l '"rkisp_rawrd2_s":0 -> "rkisp-isp-subdev":0[1]' -d /dev/media4
    camera2 = std::make_unique<CameraRawStreamWrapper>("/dev/video2", "/dev/video32",
                                                       "dev/v4l-subdev11", "/dev/video34");
    // media-ctl -l '"rkisp_rawrd2_s":0 -> "rkisp-isp-subdev":0[1]' -d /dev/media5
    camera3 = std::make_unique<CameraRawStreamWrapper>("/dev/video3", "/dev/video42",
                                                       "dev/v4l-subdev15", "/dev/video44");
#endif

    // Capture from rkisp_mainpath

    // v4l2-ctl -d /dev/video22 --set-fmt-video=width=1920,height=1080,pixelformat=NV12
    // --stream-mmap=4 --stream-to=/data/1.yuv --stream-count=1 --stream-skip=1000000

    // v4l2-ctl -d /dev/video31 --set-fmt-video=width=1920,height=1080,pixelformat=NV12
    // --stream-mmap=4 --stream-to=/data/2.yuv --stream-count=1 --stream-skip=1000000

    camera0->setup();
#if !USE_SINGLE_CAMERA
    camera1->setup();
    camera2->setup();
    camera3->setup();
#endif

#if !MONITOR_ISP_PARAMS
    camera0->streamOn();
#if !USE_SINGLE_CAMERA
    camera1->streamOn();
    camera2->streamOn();
    camera3->streamOn();
#endif
#endif

    camera0->start();
#if !USE_SINGLE_CAMERA
    camera1->start();
    camera2->start();
    camera3->start();
#endif

    while (running) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }

#if !MONITOR_ISP_PARAMS
    camera0->streamOff();
#if !USE_SINGLE_CAMERA
    camera1->streamOff();
    camera2->streamOff();
    camera3->streamOff();
#endif
#endif
    camera0->stop();
#if !USE_SINGLE_CAMERA
    camera1->stop();
    camera2->stop();
    camera3->stop();
#endif

    camera0->tearDown();
#if !USE_SINGLE_CAMERA
    camera1->tearDown();
    camera2->tearDown();
    camera3->tearDown();
#endif

    return 0;
}
