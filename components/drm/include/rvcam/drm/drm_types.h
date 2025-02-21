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
#ifndef ROCKCHIP_RVCAM_DRM_TYPES_H
#define ROCKCHIP_RVCAM_DRM_TYPES_H

#include <xf86drmMode.h>

#include <cstdlib>
#include <memory>

typedef struct _drmModeModeInfo drmModeModeInfo;
typedef struct _drmModeConnector drmModeConnector;
typedef struct _drmModeCrtc drmModeCrtc;
typedef struct _drmModeEncoder drmModeEncoder;
typedef struct _drmModeFB drmModeFB;
typedef struct _drmModeObjectProperties drmModeObjectProperties;
typedef struct _drmModePlane drmModePlane;
typedef struct _drmModePlaneRes drmModePlaneRes;
typedef struct _drmModeProperty drmModePropertyRes;
typedef struct _drmModeAtomicReq drmModeAtomicReq;
typedef struct _drmModePropertyBlob drmModePropertyBlobRes;
typedef struct _drmModeRes drmModeRes;
typedef struct _drmVersion drmVersion;
typedef struct drm_color_lut drm_color_lut;
typedef struct drm_color_ctm drm_color_ctm;
typedef struct hdr_output_metadata drm_hdr_output_metadata;

namespace rockchip {
namespace rvcam {

// Function object which invokes 'free' on its parameter, which must be
// a pointer. Can be used to store malloc-allocated pointers in std::unique_ptr:
//
// std::unique_ptr<int, base::FreeDeleter> foo_ptr(
//     static_cast<int*>(malloc(sizeof(int))));
struct FreeDeleter {
    inline void operator()(void* ptr) const { free(ptr); }
};

struct DrmResourcesDeleter {
    void operator()(drmModeRes* resources) const;
};
struct DrmConnectorDeleter {
    void operator()(drmModeConnector* connector) const;
};
struct DrmCrtcDeleter {
    void operator()(drmModeCrtc* crtc) const;
};
struct DrmEncoderDeleter {
    void operator()(drmModeEncoder* encoder) const;
};
struct DrmObjectPropertiesDeleter {
    void operator()(drmModeObjectProperties* properties) const;
};
struct DrmPlaneDeleter {
    void operator()(drmModePlane* plane) const;
};
struct DrmPlaneResDeleter {
    void operator()(drmModePlaneRes* plane_res) const;
};
struct DrmPropertyDeleter {
    void operator()(drmModePropertyRes* property) const;
};
struct DrmAtomicReqDeleter {
    void operator()(drmModeAtomicReq* property) const;
};
struct DrmPropertyBlobDeleter {
    void operator()(drmModePropertyBlobRes* property) const;
};
struct DrmFramebufferDeleter {
    void operator()(drmModeFB* framebuffer) const;
};
struct DrmVersionDeleter {
    void operator()(drmVersion* version) const;
};

typedef std::unique_ptr<drmModeRes, DrmResourcesDeleter> ScopedDrmResourcesPtr;
typedef std::unique_ptr<drmModeConnector, DrmConnectorDeleter> ScopedDrmConnectorPtr;
typedef std::unique_ptr<drmModeCrtc, DrmCrtcDeleter> ScopedDrmCrtcPtr;
typedef std::unique_ptr<drmModeEncoder, DrmEncoderDeleter> ScopedDrmEncoderPtr;
typedef std::unique_ptr<drmModeObjectProperties, DrmObjectPropertiesDeleter>
        ScopedDrmObjectPropertyPtr;
typedef std::unique_ptr<drmModePlane, DrmPlaneDeleter> ScopedDrmPlanePtr;
typedef std::unique_ptr<drmModePlaneRes, DrmPlaneResDeleter> ScopedDrmPlaneResPtr;
typedef std::unique_ptr<drmModePropertyRes, DrmPropertyDeleter> ScopedDrmPropertyPtr;
typedef std::unique_ptr<drmModeAtomicReq, DrmAtomicReqDeleter> ScopedDrmAtomicReqPtr;
typedef std::unique_ptr<drmModePropertyBlobRes, DrmPropertyBlobDeleter> ScopedDrmPropertyBlobPtr;
typedef std::unique_ptr<drmModeFB, DrmFramebufferDeleter> ScopedDrmFramebufferPtr;
typedef std::unique_ptr<drmVersion, DrmVersionDeleter> ScopedDrmVersionPtr;

typedef std::unique_ptr<drm_color_lut, FreeDeleter> ScopedDrmColorLutPtr;
typedef std::unique_ptr<drm_color_ctm, FreeDeleter> ScopedDrmColorCtmPtr;
typedef std::unique_ptr<drm_hdr_output_metadata, FreeDeleter> ScopedDrmHdrOutputMetadataPtr;

}  // namespace rvcam
}  // namespace rockchip

#endif
