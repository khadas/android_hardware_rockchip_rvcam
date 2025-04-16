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

#include "rvcam_stream_factory.h"

#include <rvcam/base/error.h>
#include <rvcam/base/log.h>
#include <rvcam/base/thread.h>
#include <rvcam/rvcam_api.h>
#include <rvcam/rvcam_types.h>

#include <fcntl.h>
#include <signal.h>

#include <cstring>
#include <mutex>
#include <vector>

using ::rockchip::rvcam::RvcamStream;

#define DEFAULT_COUNT 1
#define DEFAULT_STREAM_ID 0

static std::vector<std::unique_ptr<RvcamStream>> g_streams;

struct TestParams {
    int count = DEFAULT_COUNT;
    int stream_id = DEFAULT_STREAM_ID;
    RvcamStream::StreamConfig stream_config;
};

static void print_usage(const char* prog_name) {
    printf("Usage: %s [options]\n", prog_name);
    printf("Options:\n");
    printf("  -c, --count <number>   Camera number (default: 1)\n");
    printf("  -s, --stream <id>      Camera stream ID (default: 0)\n");
    printf("  -w, --width <pixels>   Frame width (default: 1920)\n");
    printf("  -h, --height <pixels>  Frame height (default: 1440)\n");
    printf("  -f, --format <format>  Image format (default: NV12)\n");
    printf("  --help                 Show this help message\n");
}

static TestParams parse_arguments(int argc, char** argv) {
    TestParams params;

    for (int i = 1; i < argc; i++) {
        std::string arg = argv[i];

        if (arg == "--help") {
            print_usage(argv[0]);
            exit(0);
        } else if (arg == "-c" || arg == "--count") {
            if (i + 1 < argc) {
                params.count = std::atoi(argv[++i]);
            }
        } else if (arg == "-s" || arg == "--stream") {
            if (i + 1 < argc) {
                params.stream_id = std::atoi(argv[++i]);
            }
        } else if (arg == "-w" || arg == "--width") {
            if (i + 1 < argc) {
                params.stream_config.width = std::atoi(argv[++i]);
            }
        } else if (arg == "-h" || arg == "--height") {
            if (i + 1 < argc) {
                params.stream_config.height = std::atoi(argv[++i]);
            }
        } else if (arg == "-f" || arg == "--format") {
            if (i + 1 < argc) {
                unsigned int format_len = strlen(argv[i + 1]);
                if (format_len < 4) {
                    LOG_ERROR("rvcam_test", "invalid format %s, using defaults", argv[i + 1]);
                    return params;
                }
                char* format = argv[i + 1];
                params.stream_config.format = RVCAM_FOURCC(toupper(format[0]), toupper(format[1]),
                                                           toupper(format[2]), toupper(format[3]));
            }
        }
    }

    return params;
}

static void cleanup_resources() {
    for (auto& stream : g_streams) {
        stream->Stop();
    }
    g_streams.clear();
    rvcam_uninitialize();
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
    int ret = 0;
    TestParams params = parse_arguments(argc, argv);

    rvcam_init_t init{};
    ret = rvcam_initialize(&init);
    if (ret) {
        LOG_ERROR("rvcam_test", "failed to rvcam_initialize");
        cleanup_resources();
        return ret;
    }

    unsigned int queryNumInputs = 0;
    std::vector<rvcam_input_t> inputLists{};
    ret = rvcam_query_inputs(NULL, 0, &queryNumInputs);
    if (ret != OK || queryNumInputs == 0) {
        LOG_ERROR("rvcam_test", "failed to rvcam_query_inputs");
        cleanup_resources();
        return ret;
    } else {
        inputLists.resize(queryNumInputs);
        ret = rvcam_query_inputs(inputLists.data(), queryNumInputs, &queryNumInputs);
        if (ret != OK) {
            LOG_ERROR("rvcam_test", "failed to rvcam_query_inputs");
            cleanup_resources();
            return ret;
        }
    }

    if (params.count > queryNumInputs) {
        LOG_ERROR("rvcam_test", "invalid input count %d", params.count);
        cleanup_resources();
        return -ENODEV;
    }

    // Create streams based on count
    if (params.count > DEFAULT_COUNT) {
        for (int i = 0; i < params.count; i++) {
            RvcamStream::StreamConfig config = params.stream_config;
            config.stream_id = i;
            auto stream = RvcamStream::CreateStream(config);
            if (!stream) {
                LOG_ERROR("rvcam_test", "Failed to create stream %d", i);
                cleanup_resources();
                return -ENODEV;
            }
            g_streams.push_back(std::move(stream));
        }
    } else {
        // Use specified stream_id
        bool found = false;
        for (auto& input : inputLists) {
            if (input.vir_id == params.stream_id) {
                found = true;
                break;
            }
        }
        if (!found) {
            LOG_ERROR("rvcam_test", "failed to find stream id %d", params.stream_id);
            cleanup_resources();
            return -ENODEV;
        }

        params.stream_config.stream_id = params.stream_id;
        auto stream = RvcamStream::CreateStream(params.stream_config);
        if (!stream) {
            LOG_ERROR("rvcam_test", "Failed to create stream %d", params.stream_id);
            cleanup_resources();
            return -ENODEV;
        }
        g_streams.push_back(std::move(stream));
    }

    // Start all streams
    for (auto& stream : g_streams) {
        ret = stream->Start();
        if (ret != OK) {
            LOG_ERROR("rvcam_test", "Failed to start stream");
            cleanup_resources();
            return ret;
        }
    }

    RegisterSignalHandlers();
    while (1) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1000));
    }

    cleanup_resources();
    return ret;
}