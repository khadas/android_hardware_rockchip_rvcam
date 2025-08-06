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
#ifndef ROCKCHIP_RVCAM_TYPES_H
#define ROCKCHIP_RVCAM_TYPES_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdbool.h>
#include <stdint.h>
///////////////////////////////////////////////////////////////////////////////
//                   DEFINITIONS AND DECLARATIONS
///////////////////////////////////////////////////////////////////////////////

/// @brief Maximum number of planes in buffer
#define RVCAM_MAX_NUM_PLANES 4

#define RVCAM_MAX_NUM_BUFFERS 12

#define RVCAM_INPUT_NAME_LEN 80
#define RVCAM_MAX_NUM_RESOLUTIONS 10
#define RVCAM_MAX_NUM_COLOR_FMTS 5

#define RVCAM_TIMEOUT_INIFINITE (-1ULL)
#define RVCAM_TIMEOUT_NO_WAIT (0)

#define RVCAM_HDR_NUM_EXPOSURES 4

#define RVCAM_MAX_GAMMA_TABLE 128

#define RVCAM_MAX_PAYLOAD_SIZE 64
#define RVCAM_MAX_VENDOR_PAYLOAD_SIZE RVCAM_MAX_PAYLOAD_SIZE

#define RVCAM_MAX_REG_BLOCK 64

#define RVCAM_FOURCC(a, b, c, d) \
    ((uint32_t)(a) | ((uint32_t)(b) << 8) | ((uint32_t)(c) << 16) | ((uint32_t)(d) << 24))
#define RVCAM_FOURCC_BE(a, b, c, d) RVCAM_FOURCC(a, b, c, d)(| (1U << 31))

#define HAL_BUFFER_TRANSFER_ENABLE_FLAG 1
#define HAL_BUFFER_TRANSFER_DISABLE_FLAG 0

typedef void* rvcam_hndl_t;

typedef enum {
    RVCAM_FMT_DEFAULT = 0,
    RVCAM_FMT_SBGGR8 = RVCAM_FOURCC('B', 'A', '8', '1'),  /*  8  BGBG.. GRGR.. */
    RVCAM_FMT_SGBRG8 = RVCAM_FOURCC('G', 'B', 'R', 'G'),  /*  8  GBGB.. RGRG.. */
    RVCAM_FMT_SGRBG8 = RVCAM_FOURCC('G', 'R', 'B', 'G'),  /*  8  GRGR.. BGBG.. */
    RVCAM_FMT_SRGGB8 = RVCAM_FOURCC('R', 'G', 'G', 'B'),  /*  8  RGRG.. GBGB.. */
    RVCAM_FMT_SBGGR10 = RVCAM_FOURCC('B', 'G', '1', '0'), /* 10  BGBG.. GRGR.. */
    RVCAM_FMT_SGBRG10 = RVCAM_FOURCC('G', 'B', '1', '0'), /* 10  GBGB.. RGRG.. */
    RVCAM_FMT_SGRBG10 = RVCAM_FOURCC('B', 'A', '1', '0'), /* 10  GRGR.. BGBG.. */
    RVCAM_FMT_SRGGB10 = RVCAM_FOURCC('R', 'G', '1', '0'), /* 10  RGRG.. GBGB.. */
    RVCAM_FMT_SBGGR12 = RVCAM_FOURCC('B', 'G', '1', '2'), /* 12  BGBG.. GRGR.. */
    RVCAM_FMT_SGBRG12 = RVCAM_FOURCC('G', 'B', '1', '2'), /* 12  GBGB.. RGRG.. */
    RVCAM_FMT_SGRBG12 = RVCAM_FOURCC('B', 'A', '1', '2'), /* 12  GRGR.. BGBG.. */
    RVCAM_FMT_SRGGB12 = RVCAM_FOURCC('R', 'G', '1', '2'), /* 12  RGRG.. GBGB.. */
    RVCAM_FMT_SBGGR14 = RVCAM_FOURCC('B', 'G', '1', '4'), /* 14  BGBG.. GRGR.. */
    RVCAM_FMT_SGBRG14 = RVCAM_FOURCC('G', 'B', '1', '4'), /* 14  GBGB.. RGRG.. */
    RVCAM_FMT_SGRBG14 = RVCAM_FOURCC('G', 'R', '1', '4'), /* 14  GRGR.. BGBG.. */
    RVCAM_FMT_SRGGB14 = RVCAM_FOURCC('R', 'G', '1', '4'), /* 14  RGRG.. GBGB.. */
    RVCAM_FMT_SBGGR16 = RVCAM_FOURCC('B', 'Y', 'R', '2'), /* 16  BGBG.. GRGR.. */
    RVCAM_FMT_SGBRG16 = RVCAM_FOURCC('G', 'B', '1', '6'), /* 16  GBGB.. RGRG.. */
    RVCAM_FMT_SGRBG16 = RVCAM_FOURCC('G', 'R', '1', '6'), /* 16  GRGR.. BGBG.. */
    RVCAM_FMT_SRGGB16 = RVCAM_FOURCC('R', 'G', '1', '6'), /* 16  RGRG.. GBGB.. */

    RVCAM_FMT_BGR666 = RVCAM_FOURCC('B', 'G', 'R', 'H'), /* 18  BGR-6-6-6     */
    RVCAM_FMT_BGR24 = RVCAM_FOURCC('B', 'G', 'R', '3'),  /* 24  BGR-8-8-8     */
    RVCAM_FMT_RGB24 = RVCAM_FOURCC('R', 'G', 'B', '3'),  /* 24  RGB-8-8-8     */
    RVCAM_FMT_BGR32 = RVCAM_FOURCC('B', 'G', 'R', '4'),  /* 32  BGR-8-8-8-8   */
    RVCAM_FMT_ABGR32 = RVCAM_FOURCC('A', 'R', '2', '4'), /* 32  BGRA-8-8-8-8  */
    RVCAM_FMT_XBGR32 = RVCAM_FOURCC('X', 'R', '2', '4'), /* 32  BGRX-8-8-8-8  */
    RVCAM_FMT_BGRA32 = RVCAM_FOURCC('R', 'A', '2', '4'), /* 32  ABGR-8-8-8-8  */
    RVCAM_FMT_BGRX32 = RVCAM_FOURCC('R', 'X', '2', '4'), /* 32  XBGR-8-8-8-8  */
    RVCAM_FMT_RGB32 = RVCAM_FOURCC('R', 'G', 'B', '4'),  /* 32  RGB-8-8-8-8   */
    RVCAM_FMT_RGBA32 = RVCAM_FOURCC('A', 'B', '2', '4'), /* 32  RGBA-8-8-8-8  */
    RVCAM_FMT_RGBX32 = RVCAM_FOURCC('X', 'B', '2', '4'), /* 32  RGBX-8-8-8-8  */
    RVCAM_FMT_ARGB32 = RVCAM_FOURCC('B', 'A', '2', '4'), /* 32  ARGB-8-8-8-8  */
    RVCAM_FMT_XRGB32 = RVCAM_FOURCC('B', 'X', '2', '4'), /* 32  XRGB-8-8-8-8  */

    RVCAM_FMT_YUYV_8 = RVCAM_FOURCC('Y', 'U', 'Y', 'V'), /* 16  YUV 4:2:2     */
    RVCAM_FMT_YVYU_8 = RVCAM_FOURCC('Y', 'V', 'Y', 'U'), /* 16  YVU 4:2:2     */
    RVCAM_FMT_UYVY_8 = RVCAM_FOURCC('U', 'Y', 'V', 'Y'), /* 16  YUV 4:2:2     */
    RVCAM_FMT_VYUY_8 = RVCAM_FOURCC('V', 'Y', 'U', 'Y'), /* 16  YUV 4:2:2     */

    RVCAM_FMT_NV12 = RVCAM_FOURCC('N', 'V', '1', '2'), /* 12  Y/CbCr 4:2:0  */
    RVCAM_FMT_NV21 = RVCAM_FOURCC('N', 'V', '2', '1'), /* 12  Y/CrCb 4:2:0  */
    RVCAM_FMT_NV16 = RVCAM_FOURCC('N', 'V', '1', '6'), /* 16  Y/CbCr 4:2:2  */
    RVCAM_FMT_NV61 = RVCAM_FOURCC('N', 'V', '6', '1'), /* 16  Y/CrCb 4:2:2  */
    RVCAM_FMT_NV24 = RVCAM_FOURCC('N', 'V', '2', '4'), /* 24  Y/CbCr 4:4:4  */
    RVCAM_FMT_NV42 = RVCAM_FOURCC('N', 'V', '4', '2'), /* 24  Y/CrCb 4:4:4  */

    RVCAM_FMT_YUV420 = RVCAM_FOURCC('Y', 'U', '1', '2'), /* 12  YUV 4:2:0     */
    RVCAM_FMT_YVU420 = RVCAM_FOURCC('Y', 'V', '1', '2'), /* 12  YVU 4:2:0     */

    RVCAM_FMT_INVALID = (-1U),
} rvcam_color_fmt_t;

typedef enum {
    RVCAM_BUFFER_MODE_EXTERNAL,
    RVCAM_BUFFER_MODE_INTERNAL,
    RVCAM_BUFFER_MODE_TRANSPARENT,
} rvcam_buffer_mode_t;

typedef enum {
    RVCAM_BUFFER_SET_OPS_REPlACE,
    RVCAM_BUFFER_SET_OPS_ADD,
    RVCAM_BUFFER_SET_OPS_REMOVE,
    RVCAM_BUFFER_SET_OPS_CLEAR,
} rvcam_buffer_set_ops_t;

///////////////////////////////////////////////////////////////////////////////
/// Expected p_value type for rvcam_g_param/rvcam_s_param
///
///        PARAMETER                      |       TYPE               |    NOTE
/// -----------------------------------------------------------------------------
/// RVCAM_PARAM_EVENT_CB                |  ptr_value               | event callback function
/// RVCAM_PARAM_EVENT_MASK              |  uint_value              | bitmask of rvcam_event_t
/// RVCAM_PARAM_COLOR_FMT               |  color_value             |
/// RVCAM_PARAM_RESOLUTION              |  res_value               |
/// RVCAM_PARAM_BUFFER_MODE             |  uint_value              |
/// RVCAM_PARAM_BRIGHTNESS              |  uint_value              |
/// RVCAM_PARAM_CONTRAST                |  uint_value              |
/// RVCAM_PARAM_MIRROR_H                |  uint_value              | 1 to enable
/// RVCAM_PARAM_MIRROR_V                |  uint_value              | 1 to enable
/// RVCAM_PARAM_FRAME_RATE              |  uint_value              |
/// RVCAM_PARAM_VID_STD                 |  uint_value              |
/// RVCAM_PARAM_CURRENT_VID_STD         |  uint_value              |
/// RVCAM_PARAM_STATUS                  |  -                       |
/// RVCAM_PARAM_LATENCY_MAX             |  uint_value              |
/// RVCAM_PARAM_LATENCY_REDUCE_RATE     |  uint_value              |
/// RVCAM_PARAM_PRIVATE_DATA            |  ptr_value               |
/// RVCAM_PARAM_INJECTION_START         |  uint_value              |
/// RVCAM_PARAM_EXPOSURE                |  exposure_config         |
/// RVCAM_PARAM_HUE                     |  float_value             |
/// RVCAM_PARAM_SATURATION              |  float_value             |
/// RVCAM_PARAM_HDR_EXPOSURE            |  hdr_exposure_config     |
/// RVCAM_PARAM_GAMMA                   |  gamma_config            |
/// RVCAM_PARAM_OPMODE                  |  uint_value              | rvcam_opmode_type
/// RVCAM_PARAM_ISP_CTRLS               |  isp_ctrls               |
/// RVCAM_PARAM_VENDOR                  |  vendor_param            |
/// RVCAM_PARAM_INPUT_MODE              |  Input device mode       |
/// RVCAM_PARAM_MASTER                  |  boolean                 | 1 to set and 0 to release
/// RVCAM_PARAM_EVENT_CHANGE_SUBSCRIBE  |  uint_value              | Bitmask of rvcam_param_t
/// RVCAM_PARAM_EVENT_CHANGE_UNSUBSCRIBE|  uint_value              | Bitmask of rvcam_param_t

/// @brief Parameter settings
typedef enum {
    RVCAM_PARAM_EVENT_CB = 0x1,  ///< Event callback function.
    RVCAM_PARAM_EVENT_MASK,      ///< Mask of events
    RVCAM_PARAM_HOTPLUG_CB,      ///< Hotplug callback.
    RVCAM_PARAM_COLOR_FMT,       ///< Output color format.
    RVCAM_PARAM_RESOLUTION,      ///< Input dev resolution.
    RVCAM_PARAM_BUFFER_MODE,
    RVCAM_PARAM_LOCATION,     ///< Location of the cameras on the automotive devices
    RVCAM_PARAM_LENS_FACING,  ///< The direction of the camera faces
    RVCAM_PARAM_BRIGHTNESS,
    RVCAM_PARAM_CONTRAST,
    RVCAM_PARAM_MIRROR_H,  ///< Horizontal mirror.
    RVCAM_PARAM_MIRROR_V,  ///< Vertical mirror.
    RVCAM_PARAM_FRAME_RATE,
    RVCAM_PARAM_VID_STD,              ///< Video standard
    RVCAM_PARAM_CURRENT_VID_STD,      ///< Video standard
    RVCAM_PARAM_STATUS,               ///< Video lock status
    RVCAM_PARAM_LATENCY_MAX,          ///< Max buffer latency in frame done Q
    RVCAM_PARAM_LATENCY_REDUCE_RATE,  ///< Number of buffers to drop when max latency reached
    RVCAM_PARAM_PRIVATE_DATA,
    RVCAM_PARAM_INJECTION_START,
    RVCAM_PARAM_EXPOSURE,    ///< exposure setting
    RVCAM_PARAM_HUE,         ///< hue setting
    RVCAM_PARAM_SATURATION,  ///< saturation setting
    RVCAM_PARAM_HDR_EXPOSURE,
    RVCAM_PARAM_GAMMA,                     ///< gamma setting
    RVCAM_PARAM_OPMODE,                    ///< operation mode
    RVCAM_PARAM_ISP_CTRLS,                 ///< ISP controls
    RVCAM_PARAM_REMOTE_DEVICE,             ///< remote read/write
    RVCAM_PARAM_VENDOR,                    ///< vendor param
    RVCAM_PARAM_INPUT_MODE,                ///< Input device mode.
    RVCAM_PARAM_MASTER,                    ///< Set the client as master
    RVCAM_PARAM_EVENT_CHANGE_SUBSCRIBE,    ///< Event subscription
    RVCAM_PARAM_EVENT_CHANGE_UNSUBSCRIBE,  ///< Event unsubscribe
    RVCAM_PARAM_GET_HOTPLUG_STATE,         ///< Get hotplug state
    RVCAM_PARAM_NUM,                       ///< total number of valid parameters.

    RVCAM_PARAM_MAX = 0x7FFFFFFF
} rvcam_param_t;

typedef enum {
    RVCAM_FIELD_UNKNOWN = 0,
    RVCAM_FIELD_ODD,
    RVCAM_FIELD_EVEN,
    RVCAM_FIELD_ODD_EVEN,
    RVCAM_FIELD_EVEN_ODD
} rvcam_field_t;

typedef enum {
    RVCAM_EXPOSURE_AUTO,
    RVCAM_EXPOSURE_MANUAL,
    RVCAM_EXPOSURE_SEMI_AUTO,
    RVCAM_EXPOSURE_LUX_IDX
} rvcam_exposure_mode_t;

/// @brief Gamma parameter type
typedef enum {
    RVCAM_GAMMA_EXPONENT,    /// set gamma value in a float
    RVCAM_GAMMA_KNEEPOINTS,  /// set array of gamma values
} rvcam_gamma_type_t;

/// @brief Frame drop modes
typedef enum {
    RVCAM_KEEP_ALL_FRAMES,     ///< Max fps
    RVCAM_KEEP_EVERY_2FRAMES,  ///< 1/2 Max fps
    RVCAM_KEEP_EVERY_3FRAMES,  ///< 1/3 Max fps
    RVCAM_KEEP_EVERY_4FRAMES,  ///< 1/4 Max fps
    RVCAM_DROP_ALL_FRAMES,     ///< 0 fps
    RVCAM_FRAMEDROP_MANUAL     /// Set period/pattern manually
} rvcam_frame_drop_mode_t;

/// @brief Input operation modes
typedef enum {
    RVCAM_OPMODE_RAW_DUMP,
    RVCAM_OPMODE_SHDR,
    RVCAM_OPMODE_INJECT,
    RVCAM_OPMODE_PAIRED_INPUT,
    RVCAM_OPMODE_DEINTERLACE,
    RVCAM_OPMODE_MAX
} rvcam_opmode_type;

/// @brief Initialization parameters
typedef struct {
    unsigned int flags;
    unsigned int version;
    const char* debug_tag;
    int64_t timeout;  // Timeout for initialization
    unsigned int reserved[4];
} rvcam_init_t;

/// @brief Resolution
typedef struct {
    unsigned int width;
    unsigned int height;
    float fps;
} rvcam_res_t;

/// @brief Input Mode
typedef struct {
    rvcam_color_fmt_t fmt;
    rvcam_res_t res;
} rvcam_mode_t;

/// @brief Input description flags
typedef enum {
    RVCAM_INPUT_FLAG_CONTENT_PROTECTED = 1 << 0,  ///< Content protection enabled
    RVCAM_INPUT_FLAG_PAIRED = 1 << 1              ///< Paired input stream
} rvcam_input_flag_t;

/// @brief Image Crop
typedef struct {
    int x;
    int y;
    int width;
    int height;
} rvcam_rect_t;

/// @brief Image Transform
typedef enum {
    RVCAM_ROTATE_NONE = 0,
    RVCAM_ROTATE_90 = 1 << 0,
    RVCAM_ROTATE_180 = 1 << 1,
    RVCAM_ROTATE_270 = 1 << 2,
    RVCAM_FLIP_H = 1 << 3,
    RVCAM_FLIP_V = 1 << 4,
    RVCAM_FLIP_H_V = 1 << 5,
} rvcam_transform_t;

/// @brief Camera Location
typedef enum {
    RVCAM_LOCATION_INTERIOR,
    RVCAM_LOCATION_EXTERIOR_OTHER,
    RVCAM_LOCATION_EXTERIOR_FRONT,
    RVCAM_LOCATION_EXTERIOR_REAR,
    RVCAM_LOCATION_EXTERIOR_LEFT,
    RVCAM_LOCATION_EXTERIOR_RIGHT,
    RVCAM_LOCATION_EXTRA_OTHER,
    RVCAM_LOCATION_EXTRA_FRONT,
    RVCAM_LOCATION_EXTRA_REAR,
    RVCAM_LOCATION_EXTRA_LEFT,
    RVCAM_LOCATION_EXTRA_RIGHT,
} rvcam_location_t;

/// @brief Camera Direction
typedef enum {
    RVCAM_LENS_FACING_EXTERIOR_OTHER,
    RVCAM_LENS_FACING_EXTERIOR_FRONT,
    RVCAM_LENS_FACING_EXTERIOR_REAR,
    RVCAM_LENS_FACING_EXTERIOR_LEFT,
    RVCAM_LENS_FACING_EXTERIOR_RIGHT,
    RVCAM_LENS_FACING_INTERIOR_OTHER,
    RVCAM_LENS_FACING_INTERIOR_SEAT_ROW_1_LEFT,
    RVCAM_LENS_FACING_INTERIOR_SEAT_ROW_1_CENTER,
    RVCAM_LENS_FACING_INTERIOR_SEAT_ROW_1_RIGHT,
    RVCAM_LENS_FACING_INTERIOR_SEAT_ROW_2_LEFT,
    RVCAM_LENS_FACING_INTERIOR_SEAT_ROW_2_CENTER,
    RVCAM_LENS_FACING_INTERIOR_SEAT_ROW_2_RIGHT,
    RVCAM_LENS_FACING_INTERIOR_SEAT_ROW_3_LEFT,
    RVCAM_LENS_FACING_INTERIOR_SEAT_ROW_3_CENTER,
    RVCAM_LENS_FACING_INTERIOR_SEAT_ROW_3_RIGHT,
} rvcam_lens_facing_t;

/// @brief Camera Orientation
typedef struct {
    float roll;
    float pitch;
    float yaw;
} rvcam_orientation_t;

/// @brief Camera Instrinsic
typedef struct {
    float fx;
    float fy;
    float cx;
    float cy;
} rvcam_instrinsic_t;

/// @brief Camera Fov
typedef struct {
    float hfov;
    float vfov;
} rvcam_fov_t;

/// @brief Camera Distortion
typedef struct {
    double k1;
    double k2;
    double p1;
    double p2;
    double k3;
} rvcam_distortion_t;

/// @brief Input description
typedef struct {
    unsigned int vir_id;
    unsigned int phy_id;

    rvcam_res_t res[RVCAM_MAX_NUM_RESOLUTIONS];  ///< Array of supported resolutions in pixels
    unsigned int num_res;                        ///< Number of supported resolutions

    rvcam_color_fmt_t color_fmt[RVCAM_MAX_NUM_COLOR_FMTS];  ///< Array of supported color formats
    unsigned int num_color_fmt;                             ///< Number of supported color formats

    unsigned int flags;  ///< bitmask of rvcam_input_flag_t
    char port;
    char sub_channel;
    char status;
} rvcam_input_t;

/// @brief Buffer plane definition
typedef struct {
    unsigned int width;   ///< width in pixels
    unsigned int height;  ///< height in pixels
    unsigned int stride;  ///< stride in bytes
    unsigned int size;    ///< size in bytes
    uintptr_t p_buf;
    int fd;
} rvcam_plane_t;

/// @brief Buffer definition
typedef struct {
    rvcam_plane_t planes[RVCAM_MAX_NUM_PLANES];
    unsigned int n_planes;
    uint64_t cookies;
    rvcam_color_fmt_t color_fmt;
    rvcam_rect_t source_crop;
    rvcam_transform_t transform;
} rvcam_buffer_t;

/// @brief Buffer flag bits
typedef enum {
    RVCAM_BUFFER_FLAG_SECURE = 1 << 0,   ///< buffer is secured
    RVCAM_BUFFER_FLAG_CACHE = 1 << 1,    ///< buffer is cached
    RVCAM_BUFFER_FLAG_OS_HNDL = 1 << 4,  ///< buffer pointer refers to an OS memory handle
} rvcam_buffer_flag_t;

/// @brief Set buffer definition
typedef struct {
    rvcam_color_fmt_t color_fmt;

    rvcam_buffer_t* buffers;  ///< Array of buffers
    unsigned int n_buffers;   ///< Number of buffers in list
    bool is_group;            ///< indicate whether buffers belong to the same frame

    unsigned int flags;  ///< bitmask of rvcam_buffer_flag_t
} rvcam_buffers_t;

/// @brief Frame done payload
typedef struct {
    uint64_t idx;  ///< index into the rvcam_buffers_t buffers table
    unsigned int flags;
    unsigned int seq_no;        ///< sequence number (i.e. frame ID)
    uint64_t timestamp;         ///< monotonic timestamp
    uint64_t timestamp_system;  ///< system timestamp
    uint64_t sof_qtimestamp;    ///< sof qtimer timestamp
    rvcam_field_t field_type;
    int release_fence;
} rvcam_frame_info_t;

/// @brief structure to hold vendor param and vendor event payload
typedef struct {
    unsigned int data[RVCAM_MAX_VENDOR_PAYLOAD_SIZE];
} rvcam_vendor_param_t;

/// @brief structure to hold frame freeze payload
typedef struct {
    unsigned int state;     ///< frame freeze state (e.g. detected, cleared, etc...)
    unsigned int seq_no;    ///< frame id impacted
    unsigned int data[16];  ///< additional data as needed (e.g. cookies, etc...)
} rvcam_frame_freeze_t;

/// @brief Event type definition
typedef enum {
    RVCAM_EVENT_FRAME_READY = 1 << 0,       ///< Frame ready to be dequeued using get_frame API
    RVCAM_EVENT_INPUT_SIGNAL = 1 << 1,      ///< Payload will contain rvcam_input_signal_t
    RVCAM_EVENT_ERROR = 1 << 2,             ///< Error event with rvcam_event_error_t payload
    RVCAM_EVENT_VENDOR = 1 << 3,            ///< Vendor event
    RVCAM_EVENT_PROPERTY_NOTIFY = 1 << 4,   ///< Property events
    RVCAM_EVENT_FRAME_SOF = 1 << 5,         ///< SOF event
    RVCAM_EVENT_RECOVERY = 1 << 6,          ///< Recovery in progress event
    RVCAM_EVENT_RECOVERY_SUCCESS = 1 << 7,  ///< Recovery successful event
    RVCAM_EVENT_ERROR_ABORTED = 1 << 8,     ///< Recovery failed event
    RVCAM_EVENT_FRAME_FREEZE = 1 << 9,  ///< Frozen frame event with rvcam_frame_freeze_t payload
    RVCAM_EVENT_HOST_READY = 1 << 10,   ///< Host ready event
} rvcam_event_t;

/// @brief Input Event payload definition
typedef enum { RVCAM_INPUT_SIGNAL_VALID = 0, RVCAM_INPUT_SIGNAL_LOST } rvcam_input_signal_t;

/// @brief Error event payload definition
typedef enum {
    RVCAM_FATAL_ERROR = 0,
    RVCAM_CONN_ERROR,
    RVCAM_IFE_OVERFLOW_ERROR,
    RVCAM_FRAMESYNC_ERROR
} rvcam_event_error_t;

///////////////////////////////////////////////////////////////////////////////
/// @brief Union to hold possible values to p_payload in rvcam_event_cb_t
///
///        EVENT ID                      |       TYPE               |    NOTE
/// ---------------------------------------------------------------------------
/// RVCAM_EVENT_FRAME_READY            | N/A                      |
/// RVCAM_EVENT_INPUT_SIGNAL           | uint_payload             | rvcam_input_signal_t
/// RVCAM_EVENT_ERROR                  | uint_paylaod             | rvcam_event_error_t
/// RVCAM_EVENT_VENDOR                 | array                    |
/// RVCAM_EVENT_PROPERTY_NOTIFY        | uint_paylaod             |
/// RVCAM_EVENT_FRAME_FREEZE           | rvcam_frame_freeze_t   |
///////////////////////////////////////////////////////////////////////////////
typedef union {
    uint64_t uint_payload;                       ///< unsigned int type
    rvcam_frame_freeze_t frame_freeze;           ///< Frame freeze
    rvcam_vendor_param_t vendor_data;            ///< vendor data paylaod
    unsigned int array[RVCAM_MAX_PAYLOAD_SIZE];  ///< max event payload
} rvcam_event_payload_t;

/// @brief structure to hold manual exposure parameters
typedef struct {
    rvcam_exposure_mode_t exposure_mode_type;
    float exposure_time;       ///< time in ms
    float gain;                ///< 1.0 to Max supported in sensor
    float target;              ///< for SEMI_AUTO mode
    float lux_index;           ///< for LUX_IDX mode
    unsigned int reserved[4];  ///< extra params that may be needed
} rvcam_exposure_config_t;

/// @brief structure to hold manual exposure parameters
typedef struct {
    rvcam_exposure_mode_t exposure_mode_type;
    unsigned int hdr_mode;
    unsigned int num_exposures;
    float exposure_time[RVCAM_HDR_NUM_EXPOSURES];  ///< time in ms
    float exposure_ratio[RVCAM_HDR_NUM_EXPOSURES];
    float gain[RVCAM_HDR_NUM_EXPOSURES];  ///< 1.0 to Max supported in sensor
    float target;                         ///< for SEMI_AUTO mode
    float lux_index;                      ///< for LUX_IDX mode
} rvcam_hdr_exposure_config_t;

/// @brief structure to hold manual gamma parameters
typedef struct {
    rvcam_gamma_type_t config_type;  /// gamma configure mode
    union {
        float f_value;
        struct {
            unsigned int length;
            unsigned int* p_value;
        } table;
    } gamma;
} rvcam_gamma_config_t;

/// @brief structure to hold remote write/read parameters
typedef struct {
    int write;
    unsigned int reg_addr;
    unsigned int reg_val[RVCAM_MAX_REG_BLOCK];
    unsigned int length;
} rvcam_remotecci_config_t;

/// @brief structure to hold frame rate parameters
typedef struct {
    rvcam_frame_drop_mode_t frame_drop_mode;
    unsigned char frame_drop_period;  ///< only effective when frame_drop_mode =
                                      ///< RVCAM_FRAMEDROP_MANUAL, max value 31
    unsigned int
            frame_drop_pattern;  ///< only effective when frame_drop_mode = RVCAM_FRAMEDROP_MANUAL
} rvcam_frame_rate_t;

typedef enum {
    RVCAM_CONTROL_AE_LOCK = 0x0,
    RVCAM_CONTROL_AE_MODE,
    RVCAM_CONTROL_AWB_LOCK,
    RVCAM_CONTROL_AWB_MODE,
    RVCAM_CONTROL_EFFECT_MODE,
    RVCAM_CONTROL_MODE,
    RVCAM_CONTROL_SCENE_MODE,
    RVCAM_CONTROL_AE_ANTIBANDING_MODE,

    RVCAM_ISP_PARAM_NUM  /// total number of valid parameters.
} rvcam_isp_param_t;

// CONTROL_AE_LOCK
typedef enum rvcam_ctrl_ae_lock {
    RVCAM_CONTROL_AE_LOCK_OFF,
    RVCAM_CONTROL_AE_LOCK_ON,
} rvcam_ctrl_ae_lock_t;

// CONTROL_AE_MODE
typedef enum rvcam_ctrl_ae_mode {
    RVCAM_CONTROL_AE_MODE_MANUAL,
    RVCAM_CONTROL_AE_MODE_AUTO,
} rvcam_ctrl_ae_mode_t;

// CONTROL_AWB_LOCK
typedef enum rvcam_ctrl_awb_lock {
    RVCAM_CONTROL_AWB_LOCK_OFF,
    RVCAM_CONTROL_AWB_LOCK_ON,
} rvcam_ctrl_awb_lock_t;

// CONTROL_AWB_MODE
typedef enum rvcam_ctrl_awb_mode {
    RVCAM_CONTROL_AWB_MODE_OFF,
    RVCAM_CONTROL_AWB_MODE_AUTO,
    RVCAM_CONTROL_AWB_MODE_INCANDESCENT,
    RVCAM_CONTROL_AWB_MODE_FLUORESCENT,
    RVCAM_CONTROL_AWB_MODE_WARM_FLUORESCENT,
    RVCAM_CONTROL_AWB_MODE_DAYLIGHT,
    RVCAM_CONTROL_AWB_MODE_CLOUDY_DAYLIGHT,
    RVCAM_CONTROL_AWB_MODE_TWILIGHT,
    RVCAM_CONTROL_AWB_MODE_SHADE,
} rvcam_ctrl_awb_mode_t;

// CONTROL_EFFECT_MODE
typedef enum rvcam_ctrl_control_effect_mode {
    RVCAM_CONTROL_EFFECT_MODE_OFF,
    RVCAM_CONTROL_EFFECT_MODE_MONO,
    RVCAM_CONTROL_EFFECT_MODE_NEGATIVE,
    RVCAM_CONTROL_EFFECT_MODE_SOLARIZE,
    RVCAM_CONTROL_EFFECT_MODE_SEPIA,
    RVCAM_CONTROL_EFFECT_MODE_POSTERIZE,
    RVCAM_CONTROL_EFFECT_MODE_WHITEBOARD,
    RVCAM_CONTROL_EFFECT_MODE_BLACKBOARD,
    RVCAM_CONTROL_EFFECT_MODE_AQUA,
} rvcam_ctrl_control_effect_mode_t;

// CONTROL_MODE
typedef enum rvcam_ctrl_control_mode {
    RVCAM_CONTROL_MODE_OFF,
    RVCAM_CONTROL_MODE_AUTO,
    RVCAM_CONTROL_MODE_USE_SCENE_MODE,
    RVCAM_CONTROL_MODE_OFF_KEEP_STATE,
} rvcam_ctrl_control_mode_t;

// CONTROL_SCENE_MODE
typedef enum rvcam_ctrl_control_scene_mode {
    RVCAM_CONTROL_SCENE_MODE_DISABLED = 0,
    RVCAM_CONTROL_SCENE_MODE_FACE_PRIORITY,
    RVCAM_CONTROL_SCENE_MODE_ACTION,
    RVCAM_CONTROL_SCENE_MODE_PORTRAIT,
    RVCAM_CONTROL_SCENE_MODE_LANDSCAPE,
    RVCAM_CONTROL_SCENE_MODE_NIGHT,
    RVCAM_CONTROL_SCENE_MODE_NIGHT_PORTRAIT,
    RVCAM_CONTROL_SCENE_MODE_THEATRE,
    RVCAM_CONTROL_SCENE_MODE_BEACH,
    RVCAM_CONTROL_SCENE_MODE_SNOW,
    RVCAM_CONTROL_SCENE_MODE_SUNSET,
    RVCAM_CONTROL_SCENE_MODE_STEADYPHOTO,
    RVCAM_CONTROL_SCENE_MODE_FIREWORKS,
    RVCAM_CONTROL_SCENE_MODE_SPORTS,
    RVCAM_CONTROL_SCENE_MODE_PARTY,
    RVCAM_CONTROL_SCENE_MODE_CANDLELIGHT,
    RVCAM_CONTROL_SCENE_MODE_BARCODE,
    RVCAM_CONTROL_SCENE_MODE_HIGH_SPEED_VIDEO,
    RVCAM_CONTROL_SCENE_MODE_HDR,
    RVCAM_CONTROL_SCENE_MODE_FACE_PRIORITY_LOW_LIGHT,
    RVCAM_CONTROL_SCENE_MODE_DEVICE_CUSTOM_START = 100,
    RVCAM_CONTROL_SCENE_MODE_DEVICE_CUSTOM_END = 127,
} rvcam_ctrl_control_scene_mode_t;

// CONTROL_AE_ANTIBANDING_MODE
typedef enum rvcam_ctrl_ae_antibanding_mode {
    RVCAM_CONTROL_AE_ANTIBANDING_MODE_OFF,
    RVCAM_CONTROL_AE_ANTIBANDING_MODE_50HZ,
    RVCAM_CONTROL_AE_ANTIBANDING_MODE_60HZ,
    RVCAM_CONTROL_AE_ANTIBANDING_MODE_AUTO,
} rvcam_ctrl_ae_antibanding_mode_t;

typedef struct {
    uint64_t param_mask;  ///< Mask to indicate setting rvcam_isp_param_t
    rvcam_ctrl_ae_lock_t ae_lock;
    rvcam_ctrl_ae_mode_t ae_mode;
    rvcam_ctrl_awb_lock_t awb_lock;
    rvcam_ctrl_awb_mode_t awb_mode;
    rvcam_ctrl_control_effect_mode_t effect_mode;
    rvcam_ctrl_control_mode_t ctrl_mode;
    rvcam_ctrl_control_scene_mode_t scene_mode;
    rvcam_ctrl_ae_antibanding_mode_t ae_antibanding_mode;
} rvcam_param_isp_ctrls_t;

typedef struct {
    bool hotplug_flag;
} rvcam_param_hotplug_t;
/// @brief Union to hold possible values to p_value in rvcam_s_param and rvcam_g_param
typedef union {
    void* ptr_value;                                  ///< pointer type
    float float_value;                                ///< float type
    unsigned int uint_value;                          ///< unsigned int type
    rvcam_res_t res_value;                            ///< resolution type
    rvcam_buffer_mode_t buf_mode;                     ///< buffer transfer mode
    rvcam_color_fmt_t color_value;                    ///< color type
    rvcam_location_t location_config;                 ///< location settings
    rvcam_lens_facing_t lens_facing_config;           ///< direction settings
    rvcam_exposure_config_t exposure_config;          ///< Exposure settings
    rvcam_hdr_exposure_config_t hdr_exposure_config;  ///< HDR Exposure settings
    rvcam_gamma_config_t gamma_config;                ///< Gamma settings
    rvcam_frame_rate_t frame_rate_config;             ///< Frame rate settings
    rvcam_remotecci_config_t remotecci_config;        ///< Remote read/write settings
    rvcam_param_isp_ctrls_t isp_ctrls;                ///< Used to control isp sensor settings
    rvcam_vendor_param_t vendor_param;                ///< vendor param
    uint64_t uint64_value;                            ///< unsigned uint64 value
    int arr_padding[RVCAM_MAX_PAYLOAD_SIZE];          ///< Used to ensure union size won't change
    rvcam_param_hotplug_t hotplug_config;
} rvcam_param_value_t;

///////////////////////////////////////////////////////////////////////////////
/// @brief Event callback function definition
///
/// @param hndl       Handle of input that was opened
/// @param event_id   Event ID
/// @param p_payload  Payload particular to that event. Refer to table above for payload type.
///////////////////////////////////////////////////////////////////////////////
typedef void (*rvcam_stream_event_cb_t)(rvcam_hndl_t hndl, rvcam_hndl_t ctx, rvcam_event_t event_id,
                                        rvcam_event_payload_t* p_payload);

typedef void (*rvcam_event_cb_t)(rvcam_hndl_t ctx, int stream_id, rvcam_event_t event_id,
                                 rvcam_event_payload_t* p_payload);

typedef struct {
    rvcam_stream_event_cb_t cb;
    rvcam_hndl_t ctx;
} rvcam_stream_event_cb_info_t;

typedef struct {
    rvcam_event_cb_t cb;
    rvcam_hndl_t ctx;
} rvcam_event_cb_info_t;

#ifdef __cplusplus
}
#endif

#endif  // ROCKCHIP_RVCAM_TYPES_H
