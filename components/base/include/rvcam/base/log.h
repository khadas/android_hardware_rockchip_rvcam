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
#ifndef ROCKCHIP_RVCAM_BASE_LOG_H
#define ROCKCHIP_RVCAM_BASE_LOG_H

#include <assert.h>

#ifdef __cplusplus
extern "C" {
#endif  // __cplusplus

enum rvcam_log_severity {
    RVCAM_LOG_VERBOSE,  /*!< Verbose */
    RVCAM_LOG_DEBUG,    /*!< Debug */
    RVCAM_LOG_INFO,     /*!< Infomation */
    RVCAM_LOG_WARNNING, /*!< Warnning */
    RVCAM_LOG_ERROR,    /*!< Error */
    RVCAM_LOG_FATAL     /*!< Fatal error, throws exceptions */
};

void rvcam_log(enum rvcam_log_severity severity, const char* tag, const char* format, ...);

#undef LOG_VERBOSE
#define LOG_VERBOSE(tag, ...)                           \
    do {                                                \
        rvcam_log(RVCAM_LOG_VERBOSE, tag, __VA_ARGS__); \
    } while (0)

#undef LOG_DEBUG
#define LOG_DEBUG(tag, ...)                           \
    do {                                              \
        rvcam_log(RVCAM_LOG_DEBUG, tag, __VA_ARGS__); \
    } while (0)

#undef LOG_INFO
#define LOG_INFO(tag, ...)                           \
    do {                                             \
        rvcam_log(RVCAM_LOG_INFO, tag, __VA_ARGS__); \
    } while (0)

#undef LOG_WARNING
#define LOG_WARNING(tag, ...)                            \
    do {                                                 \
        rvcam_log(RVCAM_LOG_WARNNING, tag, __VA_ARGS__); \
    } while (0)

#undef LOG_ERROR
#define LOG_ERROR(tag, ...)                           \
    do {                                              \
        rvcam_log(RVCAM_LOG_ERROR, tag, __VA_ARGS__); \
    } while (0)

#undef LOG_FATAL
#define LOG_FATAL(tag, ...)                           \
    do {                                              \
        rvcam_log(RVCAM_LOG_FATAL, tag, __VA_ARGS__); \
        assert(0);                                    \
    } while (0)

#undef LOG_WARN_ONCE
#define LOG_WARN_ONCE(tag, ...)              \
    do {                                     \
        static bool printed = false;         \
        if (!printed) {                      \
            LOG_WARNING(tag, ##__VA_ARGS__); \
            printed = true;                  \
        }                                    \
    } while (0)

#ifdef __cplusplus
}
#endif  // __cplusplus

#endif  // ROCKCHIP_RVCAM_BASE_LOG_H
