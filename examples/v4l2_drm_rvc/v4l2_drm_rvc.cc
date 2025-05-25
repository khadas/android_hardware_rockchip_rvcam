#include <rvcam/base/error.h>
#include <rvcam/base/io_thread.h>
#include <rvcam/base/log.h>
#include <rvcam/base/thread.h>
#include <rvcam/buf/frame_buffer.h>
#include <rvcam/buf/frame_buffer_allocator.h>
#include <rvcam/v4l2/v4l2_video_device.h>
#include <utils/SystemClock.h>

#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include <atomic>
#include <vector>

#define CAPTURE_DEVICE_NODE "/dev/video0"
#define CAPTURE_IMAGE_FORMAT DRM_FORMAT_NV12
#define CAPTURE_IMAGE_WIDTH 1920
#define CAPTURE_IMAGE_HEIGHT 1280
#define CAPTURE_IMAGE_BUFFER_COUNT 4

#define DRM_ATOMIC_ADD_PROP(req, object_id, prop_id, value)           \
    if (drmModeAtomicAddProperty(req, object_id, prop_id, value) < 0) \
        LOG_ERROR("rvcam_test", "Failed to add prop[%d] to [%d]", value, prop_id);

using ::rockchip::rvcam::DrmDevice;
using ::rockchip::rvcam::DrmDumbBuffer;
using ::rockchip::rvcam::DrmDumbObject;
using ::rockchip::rvcam::DrmFrameBuffer;
using ::rockchip::rvcam::DrmFrameBufferAllocator;
using ::rockchip::rvcam::FourccFormat;
using ::rockchip::rvcam::FrameBuffer;
using ::rockchip::rvcam::FrameBufferInfo;
using ::rockchip::rvcam::FrameBufferOwner;
using ::rockchip::rvcam::FrameBufferUsage;
using ::rockchip::rvcam::GrallocFrameBuffer;
using ::rockchip::rvcam::GrallocFrameBufferAllocator;
using ::rockchip::rvcam::IoThread;
using ::rockchip::rvcam::ScopedDrmConnectorPtr;
using ::rockchip::rvcam::ScopedDrmCrtcPtr;
using ::rockchip::rvcam::ScopedDrmEncoderPtr;
using ::rockchip::rvcam::ScopedDrmObjectPropertyPtr;
using ::rockchip::rvcam::ScopedDrmPlanePtr;
using ::rockchip::rvcam::ScopedDrmPlaneResPtr;
using ::rockchip::rvcam::ScopedDrmPropertyBlob;
using ::rockchip::rvcam::ScopedDrmPropertyPtr;
using ::rockchip::rvcam::ScopedDrmResourcesPtr;
using ::rockchip::rvcam::V4l2Buffer;
using ::rockchip::rvcam::V4l2VideoDevice;

static std::shared_ptr<DrmDevice> g_drm;
static std::unique_ptr<DrmFrameBufferAllocator> g_drm_allocator{};
static std::vector<std::unique_ptr<FrameBuffer>> g_drm_buffers{};
static std::unique_ptr<V4l2VideoDevice> g_video_device;
static IoThread g_io_thread;
static std::atomic<bool> g_running{false};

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
        } else if (!strcmp(prop.get()->name, "zpos")) {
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

static void cleanup_resources() {
    if (g_running) {
        g_io_thread.Stop();
        g_io_thread.RemoveHandler(g_video_device->Fd());
        g_video_device->StreamOff();
    }
    g_running = false;
    g_drm_buffers.clear();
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
    RegisterSignalHandlers();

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
    DRM_ATOMIC_ADD_PROP(req.get(), primary_plane.get()->plane_id, primary_plane_prop.zpos, 4);

    uint32_t flags = 0;
    flags |= DRM_MODE_ATOMIC_ALLOW_MODESET;
    err = g_drm->AtomicCommit(req.get(), flags);
    if (!err) {
        LOG_ERROR("rvcam_test", "failed to allow modeset, errno: %s", strerror(errno));
    }

    g_video_device = std::make_unique<V4l2VideoDevice>(std::string(CAPTURE_DEVICE_NODE));
    auto ret = g_video_device->Open();
    if (ret) {
        LOG_ERROR("rvcam_test", "failed to open video device");
        cleanup_resources();
        return -ENODEV;
    }

    [[maybe_unused]] auto count = g_video_device->ReqBuffer(0);

    ret = g_video_device->SetFormat(CAPTURE_IMAGE_WIDTH, CAPTURE_IMAGE_HEIGHT,
                                    CAPTURE_IMAGE_FORMAT);
    if (ret) {
        LOG_ERROR("rvcam_test", "failed to set format");
        cleanup_resources();
        return -ENODEV;
    }

    count = g_video_device->ReqBuffer(CAPTURE_IMAGE_BUFFER_COUNT, V4L2_MEMORY_MMAP);

    ret = g_video_device->QueryBuffer();
    if (ret) {
        LOG_ERROR("rvcam_test", "failed to query buffer");
        cleanup_resources();
        return -ENODEV;
    }

    ret = g_video_device->ExportBuffers();
    if (ret) {
        LOG_ERROR("rvcam_test", "failed to export buffer");
        cleanup_resources();
        return -ENODEV;
    }

    FrameBufferInfo bufferInfo = {
            .owner = FrameBufferOwner::kV4l2,
            .width = CAPTURE_IMAGE_WIDTH,
            .height = CAPTURE_IMAGE_HEIGHT,
            .format = CAPTURE_IMAGE_FORMAT,
    };
    g_drm_allocator = std::make_unique<DrmFrameBufferAllocator>(g_drm);
    for (int i = 0; i < CAPTURE_IMAGE_BUFFER_COUNT; i++) {
        auto buf = g_video_device->GetBuffer();
        LOG_INFO("rvcam_test", "QueueBuffer index(%d) fd(%d)", buf->GetIndex(), buf->GetDmaFd());
        FrameBuffer* b = nullptr;
        auto ret = g_drm_allocator->ImportFromBufferFd(bufferInfo, buf->GetDmaFd(), &b);
        if (ret) {
            LOG_ERROR("rvcam_test", "failed to allocate framebuffer");
            cleanup_resources();
            return -ENODEV;
        }
        g_drm_buffers.push_back(std::move(std::unique_ptr<FrameBuffer>(b)));
        g_video_device->QueueBuffer(std::move(buf));
    }

    ret = g_video_device->StreamOn();
    g_running = true;

    g_io_thread.AddHandler(
            g_video_device->Fd(),
            [&](int, uint32_t events) mutable -> void {
                if (events & (EPOLLIN | EPOLLPRI)) {
                    auto buf = g_video_device->DequeBuffer();
                    if (buf == std::unique_ptr<V4l2Buffer>{nullptr}) {
                        LOG_ERROR("rvcam_test", "V4l2 DequeBuffer failed");
                    } else {
                        if (primary_plane.get()) {
                            uint32_t cookies = buf->GetIndex();
                            uint32_t fb_id = reinterpret_cast<DrmFrameBuffer*>(
                                                     g_drm_buffers.at(cookies).get())
                                                     ->frameBufferId();
                            err = drmCommit(g_drm, primary_plane.get(), primary_plane_prop,
                                            crtc.get(), fb_id,
                                            g_drm_buffers.at(cookies).get()->width(),
                                            g_drm_buffers.at(cookies).get()->height(), 0, 0);
                        }
                        err = g_video_device->QueueBuffer(std::move(buf));
                    }

                    static bool is_dump = false;
                    if (!is_dump) {
                        LOG_INFO("rvcam_test", "first frame start time %lld ms",
                                 ::android::elapsedRealtime());
                        is_dump = true;
                    }
                }
            },
            EPOLLIN);

    g_io_thread.Start();

    while (1) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1000));
    }

    cleanup_resources();
    return 0;
}