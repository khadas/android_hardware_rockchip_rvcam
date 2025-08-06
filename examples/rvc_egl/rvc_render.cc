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

#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES2/gl2.h>
#include <GLES2/gl2ext.h>
#include <GLES3/gl3.h>
#include <GLES3/gl3ext.h>
#include <android/native_window.h>
#include <rvcam/base/log.h>
#include <ui/Rotation.h>

#include <mutex>

using ::aidl::android::frameworks::automotive::display::Rotation;

EGLDisplay sDisplay = EGL_NO_DISPLAY;
EGLContext sContext = EGL_NO_CONTEXT;
EGLSurface sMockSurface = EGL_NO_SURFACE;
GLuint sFrameBuffer = -1;
GLuint sColorBuffer = -1;
GLuint sDepthBuffer = -1;
EGLImageKHR sKHRimage = EGL_NO_IMAGE_KHR;
unsigned sWidth = 0;
unsigned sHeight = 0;
float sAspectRatio = 0.0f;
std::mutex sMutex{};

const char* getEGLError(void) {
    switch (eglGetError()) {
        case EGL_SUCCESS:
            return "EGL_SUCCESS";
        case EGL_NOT_INITIALIZED:
            return "EGL_NOT_INITIALIZED";
        case EGL_BAD_ACCESS:
            return "EGL_BAD_ACCESS";
        case EGL_BAD_ALLOC:
            return "EGL_BAD_ALLOC";
        case EGL_BAD_ATTRIBUTE:
            return "EGL_BAD_ATTRIBUTE";
        case EGL_BAD_CONTEXT:
            return "EGL_BAD_CONTEXT";
        case EGL_BAD_CONFIG:
            return "EGL_BAD_CONFIG";
        case EGL_BAD_CURRENT_SURFACE:
            return "EGL_BAD_CURRENT_SURFACE";
        case EGL_BAD_DISPLAY:
            return "EGL_BAD_DISPLAY";
        case EGL_BAD_SURFACE:
            return "EGL_BAD_SURFACE";
        case EGL_BAD_MATCH:
            return "EGL_BAD_MATCH";
        case EGL_BAD_PARAMETER:
            return "EGL_BAD_PARAMETER";
        case EGL_BAD_NATIVE_PIXMAP:
            return "EGL_BAD_NATIVE_PIXMAP";
        case EGL_BAD_NATIVE_WINDOW:
            return "EGL_BAD_NATIVE_WINDOW";
        case EGL_CONTEXT_LOST:
            return "EGL_CONTEXT_LOST";
        default:
            return "Unknown error";
    }
}

bool prepareGL() {
    // Just trivially return success if we're already prepared
    if (sDisplay != EGL_NO_DISPLAY) {
        return true;
    }

    // Hardcoded to RGBx output display
    const EGLint config_attribs[] = {// Tag                  Value
                                     EGL_RENDERABLE_TYPE,
                                     EGL_OPENGL_ES2_BIT,
                                     EGL_RED_SIZE,
                                     8,
                                     EGL_GREEN_SIZE,
                                     8,
                                     EGL_BLUE_SIZE,
                                     8,
                                     EGL_NONE};

    // Select OpenGL ES v 3
    const EGLint context_attribs[] = {EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE};

    // Set up our OpenGL ES context associated with the default display (though we won't be visible)
    EGLDisplay display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    if (display == EGL_NO_DISPLAY) {
        LOG_ERROR("rvcam_test", "Failed to get egl display");
        return false;
    }

    EGLint major = 0;
    EGLint minor = 0;
    if (!eglInitialize(display, &major, &minor)) {
        LOG_ERROR("rvcam_test", "Failed to initialize EGL: %s", getEGLError());
        return false;
    } else {
        LOG_INFO("rvcam_test", "Intiialized EGL at %d.%d", major, minor);
    }

    // Select the configuration that "best" matches our desired characteristics
    EGLConfig egl_config;
    EGLint num_configs;
    if (!eglChooseConfig(display, config_attribs, &egl_config, 1, &num_configs)) {
        LOG_ERROR("rvcam_test", "eglChooseConfig() failed with error: %s", getEGLError());
        return false;
    }

    // Create a temporary pbuffer so we have a surface to bind -- we never intend to draw to this
    // because attachRenderTarget will be called first.
    EGLint surface_attribs[] = {EGL_WIDTH, 1, EGL_HEIGHT, 1, EGL_NONE};
    sMockSurface = eglCreatePbufferSurface(display, egl_config, surface_attribs);
    if (sMockSurface == EGL_NO_SURFACE) {
        LOG_ERROR("rvcam_test", "Failed to create OpenGL ES Mock surface: %s", getEGLError());
        return false;
    } else {
        LOG_INFO("rvcam_test", "Mock surface looks good!");
    }

    //
    // Create the EGL context
    //
    EGLContext context = eglCreateContext(display, egl_config, EGL_NO_CONTEXT, context_attribs);
    if (context == EGL_NO_CONTEXT) {
        LOG_ERROR("rvcam_test", "Failed to create OpenGL ES Context: %s", getEGLError());
        return false;
    }

    // Activate our render target for drawing
    if (!eglMakeCurrent(display, sMockSurface, sMockSurface, context)) {
        LOG_ERROR("rvcam_test", "Failed to make the OpenGL ES Context current: %s", getEGLError());
        return false;
    } else {
        LOG_INFO("rvcam_test", "We made our context current!");
    }

    // Report the extensions available on this implementation
    const char* gl_extensions = (const char*)glGetString(GL_EXTENSIONS);
    LOG_INFO("rvcam_test", "GL EXTENSIONS:\n  %s", gl_extensions);

    // Reserve handles for the color and depth targets we'll be setting up
    glGenRenderbuffers(1, &sColorBuffer);
    glGenRenderbuffers(1, &sDepthBuffer);

    // Set up the frame buffer object we can modify and use for off screen rendering
    glGenFramebuffers(1, &sFrameBuffer);
    glBindFramebuffer(GL_FRAMEBUFFER, sFrameBuffer);

    // Now that we're assured success, store object handles we constructed
    sDisplay = display;
    sContext = context;

    return true;
}

#if 1
bool attachRenderTarget(ANativeWindowBuffer* tgtBuffer, DisplayDesc desc) {
    EGLint eglImageAttributes[] = {EGL_IMAGE_PRESERVED_KHR, EGL_TRUE, EGL_NONE};
    EGLClientBuffer clientBuf = static_cast<EGLClientBuffer>(tgtBuffer);
    sKHRimage = eglCreateImageKHR(sDisplay, EGL_NO_CONTEXT, EGL_NATIVE_BUFFER_ANDROID, clientBuf,
                                  eglImageAttributes);
    if (sKHRimage == EGL_NO_IMAGE_KHR) {
        LOG_ERROR("rvcam_test", "Error creating EGLImage for target buffer: %s", getEGLError());
        return false;
    }

    // Construct a render buffer around the external buffer
    glBindRenderbuffer(GL_RENDERBUFFER, sColorBuffer);
    glEGLImageTargetRenderbufferStorageOES(GL_RENDERBUFFER, static_cast<GLeglImageOES>(sKHRimage));
    if (eglGetError() != EGL_SUCCESS) {
        LOG_ERROR("rvcam_test", "glEGLImageTargetRenderbufferStorageOES => %s", getEGLError());
        return false;
    }

    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, sColorBuffer);
    if (eglGetError() != EGL_SUCCESS) {
        LOG_ERROR("rvcam_test", "glFramebufferRenderbuffer => %s", getEGLError());
        return false;
    }

    GLenum checkResult = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    if (checkResult != GL_FRAMEBUFFER_COMPLETE) {
        LOG_ERROR("rvcam_test", "Offscreen framebuffer not configured successfully (%d: %d)",
                  checkResult, glCheckFramebufferStatus(GL_FRAMEBUFFER));
        return false;
    }

    // Store the size of our target buffer
    sWidth = desc.width;
    sHeight = desc.height;
    if (desc.orientation != Rotation::ROTATION_0 && desc.orientation != Rotation::ROTATION_180) {
        std::swap(sWidth, sHeight);
    }
    sAspectRatio = (float)sWidth / sHeight;

    // Set the viewport
    glViewport(0, 0, sWidth, sHeight);

    // We don't actually need the clear if we're going to cover the whole screen anyway
    // Clear the color buffer
    glClearColor(0.8f, 0.1f, 0.2f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);

    return true;
}
#endif

void detachRenderTarget() {
    // Drop our external render target
    if (sKHRimage != EGL_NO_IMAGE_KHR) {
        eglDestroyImageKHR(sDisplay, sKHRimage);
        sKHRimage = EGL_NO_IMAGE_KHR;
    }
}