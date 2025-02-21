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
#ifndef ROCKCHIP_RVCAM_DRM_DEVICE_H
#define ROCKCHIP_RVCAM_DRM_DEVICE_H

#include <rvcam/base/unique_fd.h>
#include <rvcam/drm/drm_types.h>

#include <stddef.h>
#include <stdint.h>

#include <memory>
#include <vector>

namespace rockchip {
namespace rvcam {

class DrmDevice;

struct DrmDumbObject {
    uint32_t width;
    uint32_t height;
    uint32_t bpp;
    uint32_t flags;
    uint32_t handle;
    uint32_t pitch;
    uint32_t stride;
    uint64_t size;
    uint64_t modifier;
    uint32_t format;
    uint32_t depth;
    uint32_t fb_id;
    int fd;
    uintptr_t addr;
    uint32_t offset;
};

class DrmPropertyBlobMetadata {
public:
    DrmPropertyBlobMetadata(DrmDevice* drm, uint32_t id);

    DrmPropertyBlobMetadata(const DrmPropertyBlobMetadata&) = delete;
    DrmPropertyBlobMetadata& operator=(const DrmPropertyBlobMetadata&) = delete;

    ~DrmPropertyBlobMetadata();

    uint32_t id() const { return id_; }

private:
    DrmDevice* drm_;  // Not owned;
    uint32_t id_;
};

using ScopedDrmPropertyBlob = std::unique_ptr<DrmPropertyBlobMetadata>;
using ScopedDrmDumbObject = std::unique_ptr<DrmDumbObject>;

class DrmDevice {
public:
    DrmDevice();
    ~DrmDevice();
    DrmDevice(const DrmDevice&) = delete;
    DrmDevice(const DrmDevice&&) = delete;
    DrmDevice& operator=(const DrmDevice&) = delete;
    DrmDevice& operator=(const DrmDevice&&) = delete;

    static bool Available();

    DrmDumbObject CreateDumbObject(unsigned int width, unsigned int height, unsigned int format,
                                   unsigned int bpp = 8);
    int DestroyDumbObject(uint32_t handle);
    void* MapDumbObject(DrmDumbObject& bo);
    void UnMapDumbObject(DrmDumbObject& bo);
    uint32_t BufferFdToHandle(uint32_t fd);
    bool CloseBufferHandle(uint32_t handle);

    ScopedDrmEncoderPtr GetEncoder(uint32_t encoder_id) const;

    ScopedDrmCrtcPtr GetCrtc(uint32_t crtc_id) const;
    bool SetCrtc(uint32_t crtc_id, uint32_t framebuffer, std::vector<uint32_t> connectors,
                 const drmModeModeInfo& mode);
    bool DisableCrtc(uint32_t crtc_id);

    bool GetCapability(uint64_t capability, uint64_t* value) const;
    bool SetCapability(uint64_t capability, uint64_t value);

    ScopedDrmConnectorPtr GetConnector(uint32_t connector_id) const;

    bool SetMaster();
    bool DropMaster();

    ScopedDrmFramebufferPtr GetFramebuffer(uint32_t framebuffer) const;
    bool RemoveFramebuffer(uint32_t framebuffer);
    bool AddFramebuffer(uint32_t width, uint32_t height, uint32_t depth, uint8_t bpp,
                        uint32_t pitch, uint32_t bo_handle, uint32_t* framebuffer);
    bool AddFramebuffer2(uint32_t width, uint32_t height, uint32_t format, uint32_t handles[4],
                         uint32_t pitches[4], uint32_t offsets[4], uint32_t* buf_id,
                         uint32_t flags);
    bool AddFramebuffer2WithModifiers(uint32_t width, uint32_t height, uint32_t format,
                                      uint32_t handles[4], uint32_t pitches[4], uint32_t offsets[4],
                                      uint64_t modifiers[4], uint32_t* buf_id, uint32_t flags);

    ScopedDrmPlaneResPtr GetPlaneResources() const;
    ScopedDrmPlanePtr GetPlane(uint32_t plane_id) const;
    bool SetPlane(uint32_t plane_id, uint32_t crtc_id, uint32_t fb_id, uint32_t flags,
                  uint32_t crtc_x, uint32_t crtc_y, uint32_t crtc_w, uint32_t crtc_h,
                  uint32_t src_x, uint32_t src_y, uint32_t src_w, uint32_t src_h);

    ScopedDrmObjectPropertyPtr GetObjectProperties(uint32_t object_id, uint32_t object_type) const;

    bool SetObjectProperty(uint32_t object_id, uint32_t object_type, uint32_t property_id,
                           uint32_t property_value);
    ScopedDrmPropertyPtr GetProperty(uint32_t id) const;
    ScopedDrmPropertyPtr GetProperty(drmModeConnector* connector, const char* name) const;
    bool SetProperty(uint32_t connector_id, uint32_t property_id, uint64_t value);

    ScopedDrmPropertyBlob CreatePropertyBlob(const void* blob, size_t size);
    ScopedDrmPropertyBlob CreatePropertyBlobWithFlags(const void* blob, size_t size,
                                                      uint32_t flags);
    void DestroyPropertyBlob(uint32_t id);
    ScopedDrmPropertyBlobPtr GetPropertyBlob(uint32_t property_id) const;
    ScopedDrmPropertyBlobPtr GetPropertyBlob(drmModeConnector* connector, const char* name) const;

    ScopedDrmResourcesPtr GetResources() const;
    ScopedDrmAtomicReqPtr AtomicAlloc() const;
    bool AtomicCommit(drmModeAtomicReqPtr req, uint32_t flags);

private:
    int Open();
    void Close();

    UniqueFd fd_;
};

}  // namespace rvcam
}  // namespace rockchip

#endif
