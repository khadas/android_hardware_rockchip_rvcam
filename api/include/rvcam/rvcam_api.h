/*
 *
 * Copyright (C) 2019-2023 Rockchip Electronics Co., Ltd. All Rights Reserved.
 *
 * This source code is protected under international copyright law.  All rights
 * reserved and protected by the copyright holders.
 * This file is confidential and only available to authorized individuals with the
 * permission of the copyright holders.  If you encounter this file and do not have
 * permission, please contact the copyright holders and delete this file.
 *
 */
#ifndef ROCKCHIP_RVCAM_API_H
#define ROCKCHIP_RVCAM_API_H

#include "rvcam_types.h"

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/*!
 * Initializes the context and connects to RVCAM server
 *
 * @param p_init_params Initialization parameters for current context, see ::rvcam_init_t
 *
 * @return The API results, 0 for success, others for failed.
 *
 * @sa rvcam_uninitialize
 */
int rvcam_initialize(rvcam_init_t* p_init_params);

/*!
 * Disconnects to RVCAM server
 *
 * @return The API results, 0 for success, others for failed.
 */
int rvcam_uninitialize(void);

/*!
 * Queries all input infomations from RVCAM
 *
 * User needs to call twice. Firstly query with p_inputs == NULL, and get
 * ret_size, then malloc memroy for p_inputs with ret_size, and query with
 * the allocated p_inputs.
 *
 * @param p_inputs The memory array for RVCAM to fill input informations
 * @param size The size of p_inputs array
 * @param ret_size The actual filled size in the p_inputs
 *
 * @return The API results, 0 for success, others for failed.
 *
 * @sa rvcam_input_t
 */
int rvcam_query_inputs(rvcam_input_t* p_inputs, unsigned int size, unsigned int* ret_size);

/*!
 * Queries diagnostics informations
 *
 * Not implemented yet.
 *
 * @param p_diag_info The memory to fill diagnostic informations
 * @param diag_size The size of the p_diag_info memory
 *
 * @return The API results, 0 for success, others for failed.
 *
 * @sa rvcam_query_inputs
 */
int rvcam_query_diagnostics(void* p_diag_info, unsigned int diag_size);

/*!
 * Opens a camera stream with virtual camera id
 *
 * @param id The ID of virtual camera to be opened
 *
 * @return The handle to access the opened virtual camera, equals to NULL if open failed
 *
 * @sa rvcam_hndl_t
 */
rvcam_hndl_t rvcam_open(int id);

/*!
 * Closes a camera stream
 *
 * @param hndl The virtual camera handle to be closed
 *
 * @return The API results, 0 for success, others for failed.
 *
 * @sa rvcam_hndl_t
 */
int rvcam_close(rvcam_hndl_t hndl);

/*!
 * Gets params from RVCAM
 *
 * @param hndl The virtual camera handle
 * @param param The parameter enum index
 * @param p_value The parameter returned
 *
 * @return The API results, 0 for success, others for failed.
 *
 * @sa rvcam_hndl_t, rvcam_param_t, rvcam_param_value_t
 */
int rvcam_g_param(rvcam_hndl_t hndl, rvcam_param_t param, rvcam_param_value_t* p_value);

/*!
 * Sets parameters for the virtual camera
 *
 * @param hndl The virtual camera handle
 * @param param The parameter enum index
 * @param p_value The parameter value to be set
 *
 * @return The API results, 0 for success, others for failed.
 *
 * @sa rvcam_hndl_t, rvcam_param_t, rvcam_param_value_t
 */
int rvcam_s_param(rvcam_hndl_t hndl, rvcam_param_t param, const rvcam_param_value_t* p_value);

/*!
 * Imports external buffers to RVCAM for this virtual camera
 *
 * @param hndl The virtual camera handle
 * @param p_buffers The buffers structure in rvcam_buffers_t
 *
 * @return The API results, 0 for success, others for failed.
 *
 * @sa rvcam_buffers_t
 */
int rvcam_s_buffers(rvcam_hndl_t hndl, rvcam_buffers_t* p_buffers);

/*!
 * Imports external buffers to RVCAM for the hardware camera assotiated
 * to this virtual camera
 *
 * @param hndl The virtual camera handle
 * @param p_buffers The buffers structure in rvcam_buffers_t
 *
 * @return The API results, 0 for success, others for failed.
 *
 * @sa rvcam_buffers_t
 */
int rvcam_s_input_buffers(rvcam_hndl_t hndl, rvcam_buffers_t* p_buffers);

/*!
 * Stream ON for the virutal camera
 *
 * If the assotiated hardware camera is not streamed on,
 * it will stream on the hardware camear first.
 *
 * @param hndl The virtual camera handle
 *
 * @return The API results, 0 for success, others for failed.
 */
int rvcam_start(rvcam_hndl_t hndl);

/*!
 * Stream OFF for the virtual camera
 *
 * @param hndl The virtual camera handle
 *
 * @return The API results, 0 for success, others for failed.
 */
int rvcam_stop(rvcam_hndl_t hndl);

/*!
 * Pause the virtual camera stream
 *
 * The assotiated hardware camera will not stop streaming
 *
 * @param hndl The virtual camera handle to be closed
 *
 * @return The API results, 0 for success, others for failed.
 */
int rvcam_pause(rvcam_hndl_t hndl);
/*!
 * Resume the virutal camera stream
 *
 * @param hndl The virtual camera handle
 *
 * @return The API results, 0 for success, others for failed.
 */
int rvcam_resume(rvcam_hndl_t hndl);

/*!
 * Get the filed frame infomations, first come first serve
 *
 * @param hndl The virtual camera handle
 *
 * @return The API results, 0 for success, others for failed.
 *
 * @sa rvcam_release_frame, rvcam_hndl_t, rvcam_frame_info_t
 */
int rvcam_get_frame(rvcam_hndl_t hndl, rvcam_frame_info_t* p_frame_info, uint64_t timeout,
                    unsigned int flags);
/*!
 * Relase the frame with buffer cookies
 *
 * The buffer is not actually released, but queued to RVCAM
 *
 * @param hndl The virtual camera handle
 * @param idx The cookies of the buffer to be released
 *
 * @return The API results, 0 for success, others for failed.
 */
int rvcam_release_frame(rvcam_hndl_t hndl, uint64_t idx);

#ifdef __cplusplus
}
#endif

#endif  // ROCKCHIP_RVCAM_API_H
