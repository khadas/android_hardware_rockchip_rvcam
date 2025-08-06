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
#ifndef RVC_RENDER_H
#define RVC_RENDER_H

#include <EGL/egl.h>
#include <GLES2/gl2.h>
#include <aidl/android/frameworks/automotive/display/DisplayDesc.h>
#include <system/window.h>

using ::aidl::android::frameworks::automotive::display::DisplayDesc;

bool prepareGL();
bool attachRenderTarget(ANativeWindowBuffer* tgtBuffer, DisplayDesc desc);
void detachRenderTarget();

#endif  // RVC_RENDER_H