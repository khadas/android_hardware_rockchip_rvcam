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
#ifndef RVC_SHADER_H
#define RVC_SHADER_H

#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES2/gl2.h>

const char vtxShader_simpleTexture[] = ""
                                       "#version 300 es                    \n"
                                       "layout(location = 0) in vec4 pos;  \n"
                                       "layout(location = 1) in vec2 tex;  \n"
                                       "uniform mat4 cameraMat;            \n"
                                       "out vec2 uv;                       \n"
                                       "void main()                        \n"
                                       "{                                  \n"
                                       "   gl_Position = cameraMat * pos;  \n"
                                       "   uv = tex;                       \n"
                                       "}                                  \n";

const char pixShader_simpleTexture[] = "#version 300 es                            \n"
                                       "precision mediump float;                   \n"
                                       "uniform sampler2D tex;                     \n"
                                       "in vec2 uv;                                \n"
                                       "out vec4 color;                            \n"
                                       "void main()                                \n"
                                       "{                                          \n"
                                       "    vec4 texel = texture(tex, uv);         \n"
                                       "    color = texel;                         \n"
                                       "}                                          \n";

// Create a program object given vertex and pixels shader source
GLuint buildShaderProgram(const char* vtxSrc, const char* pxlSrc, const char* name);

#endif  // RVC_SHADER_H