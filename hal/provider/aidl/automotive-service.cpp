/*
 * Copyright (C) 2022 The Android Open Source Project
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *      http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#include <android-base/logging.h>
#include <android/binder_manager.h>
#include <android/binder_process.h>

#include <AutomotiveCameraProvider.h>

using ::android::hardware::camera::provider::implementation::AutomotiveCameraProvider;

namespace {
// Default recommended RPC thread count for camera provider implementations
const int HWBINDER_THREAD_COUNT = 6;
}  // namespace

static void signalHandler(int sig) {
    ALOGI("Handle signal %d", sig);
    rvcam_uninitialize();
}

static void registerSignalHandler() {
    struct sigaction sa;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = SA_RESTART;
    sa.sa_handler = signalHandler;

    if (sigaction(SIGTERM, &sa, nullptr) == -1) {
        ALOGE("Failed to register SIGTERM handler: %s", strerror(errno));
    }
}

int main() {
    ALOGI("CameraProvider: automotive webcam service is starting.");
    registerSignalHandler();
    ABinderProcess_setThreadPoolMaxThreadCount(HWBINDER_THREAD_COUNT);

    std::shared_ptr<AutomotiveCameraProvider> defaultProvider =
            ndk::SharedRefBase::make<AutomotiveCameraProvider>();
    const std::string serviceName =
            std::string(AutomotiveCameraProvider::descriptor) + "/automotive/0";

#ifdef LAZY_SERVICE
    binder_exception_t ret = AServiceManager_registerLazyService(defaultProvider->asBinder().get(),
                                                                 serviceName.c_str());
    LOG_ALWAYS_FATAL_IF(ret != EX_NONE,
                        "Error while registering lazy ext camera provider service: %d", ret);
#else
    binder_exception_t ret =
            AServiceManager_addService(defaultProvider->asBinder().get(), serviceName.c_str());
    LOG_ALWAYS_FATAL_IF(ret != EX_NONE, "Error while registering aut camera provider service: %d",
                        ret);
#endif

    ABinderProcess_startThreadPool();
    ABinderProcess_joinThreadPool();
    return EXIT_FAILURE;  // should not reach
}
