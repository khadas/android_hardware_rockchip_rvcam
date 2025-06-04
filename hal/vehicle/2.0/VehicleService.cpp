/*
 * Copyright (C) 2016 The Android Open Source Project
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

#define LOG_TAG "automotive.vehicle@2.0-rvcam-service"
#include <android/log.h>
#include <hidl/HidlTransportSupport.h>
#include <vhal_v2_0/EmulatedUserHal.h>
#include <vhal_v2_0/EmulatedVehicleConnector.h>
#include <vhal_v2_0/EmulatedVehicleHal.h>
#include <vhal_v2_0/VehicleHalManager.h>

#include <iostream>

// libhidl:
using android::hardware::configureRpcThreadpool;
using android::hardware::joinRpcThreadpool;

using android::hardware::automotive::vehicle::V2_0::VehiclePropertyStore;
using android::hardware::automotive::vehicle::V2_0::impl::EmulatedVehicleConnector;
using android::hardware::automotive::vehicle::V2_0::impl::EmulatedVehicleHal;
using android::hardware::automotive::vehicle::V2_0::impl::VehicleEmulator;
using android::hardware::automotive::vehicle::V2_0::VehicleHalManager;

using android::status_t;
using android::OK;

int main(int /* argc */, char* /* argv */[]) {
    auto store = std::make_unique<VehiclePropertyStore>();
    auto connector = std::make_unique<EmulatedVehicleConnector>();
    auto userHal = connector->getEmulatedUserHal();
    auto hal = std::make_unique<EmulatedVehicleHal>(store.get(), connector.get(), userHal);
    auto emulator = std::make_unique<VehicleEmulator>(hal.get());
    auto service = std::make_unique<VehicleHalManager>(hal.get());
    connector->setValuePool(hal->getValuePool());

    configureRpcThreadpool(4, true /* callerWillJoin */);

    ALOGI("Registering as service...");
    status_t status = service->registerAsService();

    if (status != OK) {
        ALOGE("Unable to register vehicle service (%d)", status);
        return 1;
    }

    ALOGI("Ready");
    joinRpcThreadpool();

    return 1;
}
