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
#ifndef ROCKCHIP_RVCAM_EXPORT_H_
#define ROCKCHIP_RVCAM_EXPORT_H_

// Defines RVCAM_EXPORT so that functionality implemented by the net module can
// be exported to consumers, and RVCAM_EXPORT_PRIVATE that allows unit tests to
// access features not intended to be used directly by real consumers.

#if defined(COMPONENT_BUILD)
#if defined(WIN32)

#if defined(RVCAM_IMPLEMENTATION)
#define RVCAM_EXPORT __declspec(dllexport)
#define RVCAM_EXPORT_PRIVATE __declspec(dllexport)
#else
#define RVCAM_EXPORT __declspec(dllimport)
#define RVCAM_EXPORT_PRIVATE __declspec(dllimport)
#endif  // defined(NET_IMPLEMENTATION)

#else  // defined(WIN32)
#if defined(RVCAM_IMPLEMENTATION)
#define RVCAM_EXPORT __attribute__((visibility("default")))
#define RVCAM_EXPORT_PRIVATE __attribute__((visibility("default")))
#else
#define RVCAM_EXPORT
#define RVCAM_EXPORT_PRIVATE
#endif
#endif

#else  /// defined(COMPONENT_BUILD)
#define RVCAM_EXPORT
#define RVCAM_EXPORT_PRIVATE
#endif

#endif  // ROCKCHIP_RVCAM_EXPORT_H_
