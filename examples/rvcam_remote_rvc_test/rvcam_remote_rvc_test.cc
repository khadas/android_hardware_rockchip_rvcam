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

#include <cutils/properties.h>
#include <rvcam/base/error.h>
#include <rvcam/base/log.h>
#include <rvcam/base/thread.h>
#include <rvcam/buf/frame_buffer.h>
#include <rvcam/buf/frame_buffer_allocator.h>
#include <rvcam/drm/drm_device.h>
#include <rvcam/drm/drm_types.h>
#include <rvcam/imgproc/image_operator.h>
#include <rvcam/imgproc/rga_image_operator.h>
#include <rvcam/rvcam_api.h>
#include <rvcam/rvcam_types.h>
#include <utils/SystemClock.h>

#include <drm_fourcc.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/mman.h>
#include <unistd.h>
#include <xf86drm.h>
#include <xf86drmMode.h>

#include <chrono>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <fstream>
#include <map>
#include <mutex>

#define CAPTURE_DEVICE 0
#define CAPTURE_IMAGE_FORMAT DRM_FORMAT_NV12
#define CAPTURE_IMAGE_RVCAM_FORMAT RVCAM_FMT_NV12
#define CAPTURE_IMAGE_WIDTH 1920
#define CAPTURE_IMAGE_HEIGHT 1440
#define CAPTURE_IMAGE_BPP 8
#define CAPTURE_IMAGE_SIZE (CAPTURE_IMAGE_WIDTH * CAPTURE_IMAGE_HEIGHT * CAPTURE_IMAGE_BPP / 8)
#define BUFFER_NUM 4
#define DMA_ALIGN(value, align) ((((value) + ((align)-1)) / (align)) * (align))
#define DEFAULT_ALIGN 4096

#define DRM_ATOMIC_ADD_PROP(req, object_id, prop_id, value)           \
    if (drmModeAtomicAddProperty(req, object_id, prop_id, value) < 0) \
        LOG_ERROR("rvcam_test", "Failed to add prop[%d] to [%d]", value, prop_id);

using ::rockchip::rvcam::DrmDevice;
using ::rockchip::rvcam::DrmDumbObject;
using ::rockchip::rvcam::FourccFormat;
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
using ::rockchip::rvcam::ScopedDrmConnectorPtr;
using ::rockchip::rvcam::ScopedDrmCrtcPtr;
using ::rockchip::rvcam::ScopedDrmEncoderPtr;
using ::rockchip::rvcam::ScopedDrmObjectPropertyPtr;
using ::rockchip::rvcam::ScopedDrmPlanePtr;
using ::rockchip::rvcam::ScopedDrmPlaneResPtr;
using ::rockchip::rvcam::ScopedDrmPropertyBlob;
using ::rockchip::rvcam::ScopedDrmPropertyPtr;
using ::rockchip::rvcam::ScopedDrmResourcesPtr;

std::mutex g_buffer_mutex{};
std::condition_variable g_buffer_cv;
std::deque<uint64_t> g_buffer_queue{};

static bool g_streaming = false;
static std::shared_ptr<DrmDevice> g_drm;
static std::map<int, DrmDumbObject> g_dumbs;
GrallocFrameBufferAllocator g_allocator{};
std::array<std::unique_ptr<FrameBuffer>, BUFFER_NUM> g_buffers{nullptr};
static rvcam_hndl_t g_handle{nullptr};
static ::rockchip::rvcam::Thread g_thread1{};
static ::rockchip::rvcam::Thread g_thread2{};

struct plane_prop {
    int crtc_id;
    int fb_id;

    int src_x;
    int src_y;
    int src_w;
    int src_h;

    int crtc_x;
    int crtc_y;
    int crtc_w;
    int crtc_h;

    int zpos;
};

struct crtc_prop {
    int active;
    int mode_id;
};

struct connector_prop {
    int crtc_id;
};

static int drmFormatToBpp(uint32_t format) {
    switch (format) {
        case DRM_FORMAT_YUYV:
        case DRM_FORMAT_YVYU:
        case DRM_FORMAT_UYVY:
        case DRM_FORMAT_VYUY:
            return 32;
        case DRM_FORMAT_NV12:
        case DRM_FORMAT_NV21:
        case DRM_FORMAT_NV16:
        case DRM_FORMAT_NV61:
            return 8;
        case DRM_FORMAT_RGB888:
            return 24;
        default:
            return 8;
    }
}

static int drmGetConnectorProperty(const std::shared_ptr<DrmDevice>& dev,
                                   drmModeConnectorPtr connector, connector_prop* connector_prop) {
    ScopedDrmObjectPropertyPtr props;
    ScopedDrmPropertyPtr prop;

    if (connector_prop == nullptr) {
        LOG_ERROR("rvcam_test", "failed to get connector property, connector_prop is null");
        return -1;
    }

    props = dev->GetObjectProperties(connector->connector_id, DRM_MODE_OBJECT_CONNECTOR);
    if (!props.get()) {
        LOG_ERROR("rvcam_test", "failed to found props connector[%d] %s", connector->connector_id,
                  strerror(errno));
    }

    for (uint32_t i = 0; i < props.get()->count_props; i++) {
        prop = dev->GetProperty(props->props[i]);
        if (!strcmp(prop.get()->name, "CRTC_ID")) {
            connector_prop->crtc_id = prop.get()->prop_id;
        }
    }

    return 0;
}

static int drmGetCrtcProperty(const std::shared_ptr<DrmDevice>& dev, drmModeCrtcPtr crtc,
                              crtc_prop* crtc_prop) {
    ScopedDrmObjectPropertyPtr props;
    ScopedDrmPropertyPtr prop;

    if (crtc_prop == nullptr) {
        LOG_ERROR("rvcam_test", "failed to get crtc property, crtc_prop is null");
        return -1;
    }

    props = dev->GetObjectProperties(crtc->crtc_id, DRM_MODE_OBJECT_CRTC);
    if (!props.get()) {
        LOG_ERROR("rvcam_test", "failed to found props crtc[%d] %s", crtc->crtc_id,
                  strerror(errno));
        return -errno;
    }

    for (uint32_t i = 0; i < props.get()->count_props; i++) {
        prop = dev->GetProperty(props->props[i]);
        if (!strcmp(prop.get()->name, "ACTIVE")) {
            crtc_prop->active = prop.get()->prop_id;
        } else if (!strcmp(prop.get()->name, "MODE_ID")) {
            crtc_prop->mode_id = prop.get()->prop_id;
        }
    }

    return 0;
}

static int drmGetPlaneProperty(const std::shared_ptr<DrmDevice>& dev, drmModePlanePtr p,
                               plane_prop* plane_prop) {
    ScopedDrmObjectPropertyPtr props;
    ScopedDrmPropertyPtr prop;

    if (plane_prop == nullptr) {
        LOG_ERROR("rvcam_test", "failed to get plane property, plane_prop is null");
        return -1;
    }

    props = dev->GetObjectProperties(p->plane_id, DRM_MODE_OBJECT_PLANE);
    if (!props.get()) {
        LOG_ERROR("rvcam_test", "failed to found props plane[%d] %s", p->plane_id, strerror(errno));
        return -errno;
    }

    for (uint32_t i = 0; i < props.get()->count_props; i++) {
        prop = dev->GetProperty(props->props[i]);
        if (!strcmp(prop.get()->name, "CRTC_ID")) {
            plane_prop->crtc_id = prop.get()->prop_id;
        } else if (!strcmp(prop.get()->name, "FB_ID")) {
            plane_prop->fb_id = prop.get()->prop_id;
        } else if (!strcmp(prop.get()->name, "SRC_X")) {
            plane_prop->src_x = prop.get()->prop_id;
        } else if (!strcmp(prop.get()->name, "SRC_Y")) {
            plane_prop->src_y = prop.get()->prop_id;
        } else if (!strcmp(prop.get()->name, "SRC_W")) {
            plane_prop->src_w = prop.get()->prop_id;
        } else if (!strcmp(prop.get()->name, "SRC_H")) {
            plane_prop->src_h = prop.get()->prop_id;
        } else if (!strcmp(prop.get()->name, "CRTC_X")) {
            plane_prop->crtc_x = prop.get()->prop_id;
        } else if (!strcmp(prop.get()->name, "CRTC_Y")) {
            plane_prop->crtc_y = prop.get()->prop_id;
        } else if (!strcmp(prop.get()->name, "CRTC_W")) {
            plane_prop->crtc_w = prop.get()->prop_id;
        } else if (!strcmp(prop.get()->name, "CRTC_H")) {
            plane_prop->crtc_h = prop.get()->prop_id;
        } else if (!strcmp(prop.get()->name, "ZPOS")) {
            plane_prop->zpos = prop.get()->prop_id;
        }
    }

    return 0;
}

static int64_t drmGetPlanePropertyByName(const std::shared_ptr<DrmDevice>& dev, drmModePlanePtr p,
                                         const char* prop_name) {
    ScopedDrmObjectPropertyPtr props;
    ScopedDrmPropertyPtr prop;
    int64_t value = -1;

    props = dev->GetObjectProperties(p->plane_id, DRM_MODE_OBJECT_PLANE);
    if (!props.get()) {
        LOG_ERROR("rvcam_test", "failed to found props plane[%d] %s", p->plane_id, strerror(errno));
        return -1;
    }

    for (uint32_t i = 0; i < props.get()->count_props; i++) {
        prop = dev->GetProperty(props->props[i]);
        if (!strcmp(prop.get()->name, prop_name)) {
            value = props.get()->prop_values[i];
            break;
        }
    }

    return value;
}

static ScopedDrmPlanePtr drmGetPlaneByType(const std::shared_ptr<DrmDevice>& dev, int crtc_index,
                                           int type) {
    ScopedDrmPlanePtr plane = NULL;
    ScopedDrmPlaneResPtr plane_res;

    plane_res = dev->GetPlaneResources();
    for (uint32_t i = 0; i < plane_res->count_planes; i++) {
        ScopedDrmPlanePtr p = dev->GetPlane(plane_res.get()->planes[i]);
        if (!(p.get()->possible_crtcs & (1 << crtc_index))) {
            continue;
        }

        if (drmGetPlanePropertyByName(dev, p.get(), "type") == type) {
            plane = std::move(p);
            break;
        }
    }

    return plane;
}

static ScopedDrmCrtcPtr drmFoundCrtc(const std::shared_ptr<DrmDevice>& dev, drmModeResPtr res,
                                     drmModeConnector* conn, int* crtc_index) {
    int crtc_id;
    ScopedDrmEncoderPtr enc;
    ScopedDrmCrtcPtr crtc;
    uint32_t crtcs_for_connector = 0;

    crtc_id = -1;
    for (int32_t i = 0; i < res->count_encoders; i++) {
        enc = dev->GetEncoder(res->encoders[i]);
        if (enc.get()) {
            if (enc.get()->encoder_id == conn->encoder_id) {
                crtc_id = enc.get()->crtc_id;
                break;
            }
        }
    }

    /* If no active crtc was found, pick the first possible crtc */
    if (crtc_id == -1) {
        for (int32_t i = 0; i < conn->count_encoders; i++) {
            enc = dev->GetEncoder(conn->encoders[i]);
            crtcs_for_connector |= enc.get()->possible_crtcs;
        }

        if (crtcs_for_connector != 0) crtc_id = res->crtcs[ffs(crtcs_for_connector) - 1];
    }

    if (crtc_id == -1) {
        return NULL;
    }

    for (int32_t i = 0; i < res->count_crtcs; i++) {
        crtc = dev->GetCrtc(res->crtcs[i]);
        if (crtc.get()) {
            if ((uint32_t)crtc_id == crtc->crtc_id) {
                if (crtc_index) {
                    *crtc_index = i;
                }
                return crtc;
            }
        }
    }

    return NULL;
}

static ScopedDrmConnectorPtr drmFoundConn(const std::shared_ptr<DrmDevice>& dev,
                                          drmModeResPtr res) {
    ScopedDrmConnectorPtr connector = NULL;

    for (int32_t i = 0; i < res->count_connectors; ++i) {
        uint32_t conn_id = res->connectors[i];
        auto c = dev->GetConnector(conn_id);
        if (!c.get()) {
            continue;
        }
        if (c.get()->connection != DRM_MODE_CONNECTED) {
            continue;
        }
        if (c.get()->connector_type == DRM_MODE_CONNECTOR_DSI ||
            c.get()->connector_type == DRM_MODE_CONNECTOR_eDP ||
            c.get()->connector_type == DRM_MODE_CONNECTOR_LVDS) {
            connector = std::move(c);
            break;
        }
    }

    return connector;
}

static int drmCommit(const std::shared_ptr<DrmDevice>& dev, drmModePlanePtr plane, plane_prop prop,
                     drmModeCrtcPtr crtc, int buffer_fd, int width, int height, int x_off,
                     int y_off) {
    int ret;

    ret = dev->SetPlane(plane->plane_id, crtc->crtc_id, buffer_fd, 0, x_off, y_off, width, height,
                        0, 0, width << 16, height << 16);
    if (!ret) {
        LOG_ERROR("rvcam_test", "couldn't set plane: %s", strerror(errno));
        return -1;
    }

    return 0;
}

static DrmDumbObject drmCreateDumbObject(const std::shared_ptr<DrmDevice>& dev, unsigned int width,
                                         unsigned int height, unsigned int format,
                                         unsigned int bpp) {
    uint32_t handles[4], pitches[4], offsets[4];
    DrmDumbObject dumb = {};
    int ret;

    dumb = dev->CreateDumbObject(width, height, format, bpp);
    LOG_ERROR("rvcam_test", "bpp: %d", bpp);
    if (dumb.fd < 0) {
        LOG_ERROR("rvcam_test", "failed to create dumb buffer: %s", strerror(errno));
        return dumb;
    }

    if (format == DRM_FORMAT_NV12 || format == DRM_FORMAT_NV21) {
        handles[0] = dumb.handle;
        pitches[0] = dumb.pitch;
        offsets[0] = 0;
        handles[1] = dumb.handle;
        pitches[1] = pitches[0];
        offsets[1] = pitches[0] * height;
    } else if (format == DRM_FORMAT_YUYV || format == DRM_FORMAT_UYVY ||
               format == DRM_FORMAT_YVYU || format == DRM_FORMAT_VYUY ||
               format == DRM_FORMAT_NV16 || format == DRM_FORMAT_NV61) {
        handles[0] = dumb.handle;
        pitches[0] = dumb.pitch;
        offsets[0] = 0;
        handles[1] = dumb.handle;
        pitches[1] = pitches[0];
        offsets[1] = pitches[0] * height;

        handles[2] = dumb.handle;
        pitches[2] = pitches[0];
        offsets[2] = pitches[0] * height + (pitches[0] * height / 2);
    } else {
        handles[0] = dumb.handle;
        pitches[0] = dumb.pitch;
        offsets[0] = 0;
    }

    ret = dev->AddFramebuffer2(width, height, format, handles, pitches, offsets, &dumb.fb_id, 0);
    if (!ret) {
        LOG_ERROR("rvcam_drm", "failed to create framebuffer: %s, errno %d", strerror(errno),
                  errno);
        return dumb;
    }
    assert(dumb.fb_id >= 0);

    return dumb;
}

static void cleanup_resources() {
    g_streaming = false;

    if (!g_thread1.stopped()) {
        g_thread1.stop();
        g_thread1.join();
    }
    if (!g_thread2.stopped()) {
        g_thread2.stop();
        g_thread2.join();
    }

    // Stop and close rvcam
    if (g_handle) {
        rvcam_stop(g_handle);
        rvcam_close(g_handle);
    }

    // Cleanup DRM resources
    if (g_drm) {
        for (const auto& dumb : g_dumbs) {
            g_drm->RemoveFramebuffer(dumb.second.fb_id);
            g_drm->DestroyDumbObject(dumb.second.handle);
        }
    }

    // Uninitialize rvcam
    rvcam_uninitialize();
}

static void signal_handler(int sig) {
    cleanup_resources();
    exit(EXIT_SUCCESS);
}

static int RegisterSignalHandlers(void) {
    struct sigaction sa {};

    sa.sa_handler = signal_handler;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = SA_RESTART;

    if (sigaction(SIGINT, &sa, nullptr) == -1) {
        return -errno;
    }

    if (sigaction(SIGTERM, &sa, nullptr) == -1) {
        return -errno;
    }

    return 0;
}

int main(int argc, char** argv) {
    int ret = 0;

    rvcam_init_t params{};
    params.reserved[0] = 21;
    ret = rvcam_initialize(&params);
    if (ret) {
        LOG_ERROR("rvcam_test", "failed to rvcam_initialize");
        cleanup_resources();
        return ret;
    }

    unsigned int queryNumInputs = 0;
    while (!queryNumInputs) {
        ret = rvcam_query_inputs(NULL, 0, &queryNumInputs);
        if (ret || queryNumInputs == 0) {
            continue;
        } else {
            break;
        }
    }

    g_handle = rvcam_open(CAPTURE_DEVICE);
    if (g_handle == nullptr) {
        LOG_ERROR("rvcam_test", "failed to rvcam_open");
        cleanup_resources();
        return -ENODEV;
    }

    g_drm = std::make_shared<DrmDevice>();
    if (!g_drm) {
        LOG_ERROR("rvcam_test", "failed to create drm device");
        cleanup_resources();
        return -ENODEV;
    }

    ScopedDrmResourcesPtr res = g_drm->GetResources();
    auto connector = drmFoundConn(g_drm, res.get());
    if (!connector.get()) {
        LOG_ERROR("rvcam_test", "failed to find connector");
        cleanup_resources();
        return -ENODEV;
    } else {
        LOG_INFO("rvcam_test", "found connector id %d", connector.get()->connector_id);
    }

    uint32_t width = connector.get()->modes[0].hdisplay;
    uint32_t height = connector.get()->modes[0].vdisplay;
    LOG_INFO("rvcam_test", "display resolution %dx%d", width, height);

    int crtc_index = 0;
    auto crtc = drmFoundCrtc(g_drm, res.get(), connector.get(), &crtc_index);
    if (!crtc.get()) {
        LOG_ERROR("rvcam_test", "failed to find crtc connect to connector");
        cleanup_resources();
        return -ENODEV;
    } else {
        LOG_INFO("rvcam_test", "found crtc index %d, id %d", crtc_index, crtc.get()->crtc_id);
    }

    auto primary_plane = drmGetPlaneByType(g_drm, crtc_index, DRM_PLANE_TYPE_PRIMARY);
    if (!primary_plane.get()) {
        LOG_ERROR("rvcam_test", "failed to found expected primary plane");
    } else {
        LOG_INFO("rvcam_test", "found primary plane id %d", primary_plane.get()->plane_id);
    }

    auto overlay_plane = drmGetPlaneByType(g_drm, 1, DRM_PLANE_TYPE_OVERLAY);
    if (!overlay_plane.get()) {
        LOG_ERROR("rvcam_test", "failed to found expected overlay plane");
    } else {
        LOG_INFO("rvcam_test", "found overlay plane id %d", overlay_plane.get()->plane_id);
    }

    struct plane_prop primary_plane_prop = {};
    if (primary_plane.get()) {
        int err = drmGetPlaneProperty(g_drm, primary_plane.get(), &primary_plane_prop);
        if (err) {
            LOG_ERROR("rvcam_test", "failed to get primary plane property");
            cleanup_resources();
            return -ENODEV;
        }
    }

    struct plane_prop overlay_plane_prop = {};
    if (overlay_plane.get()) {
        int err = drmGetPlaneProperty(g_drm, overlay_plane.get(), &overlay_plane_prop);
        if (err) {
            LOG_ERROR("rvcam_test", "failed to get overlay plane property");
            cleanup_resources();
            return -ENODEV;
        }
    }

    struct connector_prop conn_prop = {};
    int err = drmGetConnectorProperty(g_drm, connector.get(), &conn_prop);
    if (err) {
        LOG_ERROR("rvcam_test", "failed to get connector property");
        cleanup_resources();
        return -ENODEV;
    }

    struct crtc_prop crtc_prop = {};
    err = drmGetCrtcProperty(g_drm, crtc.get(), &crtc_prop);
    if (err) {
        LOG_ERROR("rvcam_test", "failed to get crtc property");
        cleanup_resources();
        return -ENODEV;
    }

    auto blob = g_drm->CreatePropertyBlob(&(connector.get()->modes[0]),
                                          sizeof(connector.get()->modes[0]));
    auto req = g_drm->AtomicAlloc();
    DRM_ATOMIC_ADD_PROP(req.get(), crtc.get()->crtc_id, crtc_prop.active, 1);
    DRM_ATOMIC_ADD_PROP(req.get(), crtc.get()->crtc_id, crtc_prop.mode_id, blob.get()->id());
    DRM_ATOMIC_ADD_PROP(req.get(), connector.get()->connector_id, conn_prop.crtc_id,
                        crtc.get()->crtc_id);

    uint32_t flags = 0;
    flags |= DRM_MODE_ATOMIC_ALLOW_MODESET;
    err = g_drm->AtomicCommit(req.get(), flags);
    if (!err) {
        LOG_ERROR("rvcam_test", "failed to allow modeset, errno: %s", strerror(errno));
    }

    for (int i = 0; i < BUFFER_NUM; i++) {
        auto dumb = drmCreateDumbObject(g_drm, width, height, CAPTURE_IMAGE_FORMAT,
                                        drmFormatToBpp(CAPTURE_IMAGE_FORMAT));
        if (dumb.fd >= 0 && dumb.fb_id >= 0) {
            g_dumbs.insert(std::make_pair(i, std::move(dumb)));
            LOG_INFO("rvcam_test", "Created dumb fd %d, framebuffer id %d, addr %llu", dumb.fd,
                     dumb.fb_id, dumb.addr);
        } else {
            LOG_ERROR("rvcam_test", "Failed to create dumb buffer %d", i);
        }
    }

    FrameBufferInfo info = {
            .owner = FrameBufferOwner::kGralloc,
            .width = CAPTURE_IMAGE_WIDTH,
            .height = CAPTURE_IMAGE_HEIGHT,
            .format = CAPTURE_IMAGE_RVCAM_FORMAT,
            .flags = (uint64_t)FrameBufferUsage::kHwCameraWrite |
                    (uint64_t)FrameBufferUsage::kSwWriteOften |
                    (uint64_t)FrameBufferUsage::kPrivate3 |
                    (uint64_t)FrameBufferUsage::kSwReadOften,
    };

    for (int i = 0; i < BUFFER_NUM; i++) {
        FrameBuffer* b = nullptr;
        [[maybe_unused]] auto ret = g_allocator.Allocate(info, &b);
        g_buffers[i] = std::move(std::unique_ptr<FrameBuffer>(b));
    }

    rvcam_buffers_t buffers{};
    buffers.color_fmt = CAPTURE_IMAGE_RVCAM_FORMAT;
    buffers.n_buffers = BUFFER_NUM;
    buffers.buffers = (rvcam_buffer_t*)malloc(sizeof(rvcam_buffer_t) * buffers.n_buffers);
    if (buffers.buffers == NULL) {
        LOG_ERROR("rvcam_test", "Failed to allocate memory for buffers param");
        cleanup_resources();
        return -EINVAL;
    }

    for (unsigned int i = 0; i < buffers.n_buffers; i++) {
        buffers.buffers[i].n_planes = 1;
        for (unsigned int j = 0; j < buffers.buffers[i].n_planes; j++) {
            buffers.buffers[i].planes[j] = {CAPTURE_IMAGE_WIDTH,
                                            CAPTURE_IMAGE_HEIGHT,
                                            CAPTURE_IMAGE_WIDTH,
                                            CAPTURE_IMAGE_WIDTH * CAPTURE_IMAGE_HEIGHT * 3 / 2,
                                            0,
                                            -1};
            auto hndl =
                    reinterpret_cast<GrallocFrameBuffer*>(g_buffers[i].get())->GetNativeHandle();
            buffers.buffers[i].planes[0].size = g_buffers[i]->size();
            buffers.buffers[i].planes[0].fd = (hndl->data[0]);
        }
        buffers.buffers[i].cookies = i;
        buffers.buffers[i].color_fmt = CAPTURE_IMAGE_RVCAM_FORMAT;
        buffers.buffers[i].source_crop = {0, 0, 0, 0};
        buffers.buffers[i].transform = RVCAM_ROTATE_NONE;
    }
    buffers.is_group = false;
    ret = rvcam_s_buffers(g_handle, &buffers);
    if (ret) {
        LOG_ERROR("rvcam_test", "Failed to set buffers");
        cleanup_resources();
        return -EINVAL;
    }
    free(buffers.buffers);

    ret = rvcam_start(g_handle);
    if (ret) {
        LOG_ERROR("rvcam_test", "Failed to start stream");
        cleanup_resources();
        return ret;
    }

    g_streaming = true;
    g_thread1.start([&]() mutable -> void {
        rvcam_frame_info_t info{};
        uint64_t idx = 0;
        while (g_streaming) {
            auto get_ret = rvcam_get_frame(g_handle, &info, 100, 0);
            if (get_ret == OK && info.idx != 0) {
                auto it = g_dumbs.find(info.idx);
                if (it != g_dumbs.end()) {
                    std::unique_lock<std::mutex> lk(g_buffer_mutex);
                    idx = info.idx;
                    g_buffer_queue.push_back(idx);
                }
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
    });
    g_thread2.start([&]() mutable -> void {
        while (g_streaming) {
            std::unique_lock<std::mutex> lk(g_buffer_mutex);
            if (!g_buffer_queue.empty()) {
                uint64_t cookies = g_buffer_queue.front();
                g_buffer_queue.pop_front();
                if (cookies < 0) {
                    LOG_ERROR("rvcam_test", "invalid buffer cookies %ld", cookies);
                    continue;
                }

                ImageBuffer dst{};
                dst.fd = g_dumbs.at(cookies).fd;
                dst.format = CAPTURE_IMAGE_RVCAM_FORMAT;
                dst.width = g_dumbs.at(cookies).width;
                dst.height = g_dumbs.at(cookies).height;
                dst.wstride = g_dumbs.at(cookies).width;
                dst.hstride = g_dumbs.at(cookies).height;
                auto src = dst;
                src.fd = reinterpret_cast<GrallocFrameBuffer*>(g_buffers.at(cookies).get())
                                 ->plane()
                                 ->fd.Get();
                src.format = g_buffers.at(cookies).get()->fourcc();
                src.width = g_buffers.at(cookies).get()->width();
                src.height = g_buffers.at(cookies).get()->height();
                src.wstride = g_buffers.at(cookies).get()->stride();
                src.hstride = g_buffers.at(cookies).get()->height();
                auto opt = ImageOperator<RgaImageOperator>();
                if (OK != opt.cvtcolor(src, dst, src.format, dst.format, 0, 1)) {
                    LOG_ERROR("rvcam_test", "failed to RGA cvtcolor");
                    continue;
                }

                rvcam_release_frame(g_handle, cookies);

                if (primary_plane.get()) {
                    err = drmCommit(g_drm, primary_plane.get(), primary_plane_prop, crtc.get(),
                                    g_dumbs.at(cookies).fb_id, g_dumbs.at(cookies).width,
                                    g_dumbs.at(cookies).height, 0, 0);
                    if (err) {
                        LOG_ERROR("rvcam_test", "failed to commit primary plane");
                    }
                } else if (overlay_plane.get()) {
                    err = drmCommit(g_drm, overlay_plane.get(), overlay_plane_prop, crtc.get(),
                                    g_dumbs.at(cookies).fb_id, g_dumbs.at(cookies).width,
                                    g_dumbs.at(cookies).height, 0, 0);
                    if (err) {
                        LOG_ERROR("rvcam_test", "failed to commit overlay plane");
                    }
                } else {
                    LOG_ERROR("rvcam_test", "failed to find primary or overlay plane");
                    g_streaming = false;
                }

                static bool is_dump = false;
                if (!is_dump) {
                    LOG_INFO("rvcam_test", "first frame start time %lld ms",
                             ::android::elapsedRealtime());
                    is_dump = true;
                }
            }
        }
    });

    RegisterSignalHandlers();
    while (1) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1000));
    }

    cleanup_resources();
    return err;
}
