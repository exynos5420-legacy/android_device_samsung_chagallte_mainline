/*
 * SPDX-FileCopyrightText: 2026 The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 *
 * Open radio HAL for the Galaxy Tab S 10.5 LTE (XMM7160, Samsung IPC 4.1).
 */

#define LOG_TAG "samsung-ipc-radio"

#include <android-base/logging.h>
#include <android/binder_manager.h>
#include <android/binder_process.h>

#include "RadioServices.h"

using namespace android::hardware::radio::samsung;

template <typename T>
static std::shared_ptr<T> add(const char* instance) {
    auto s = ndk::SharedRefBase::make<T>();
    std::string name = std::string(T::descriptor) + "/" + instance;
    CHECK_EQ(AServiceManager_addService(s->asBinder().get(), name.c_str()), STATUS_OK) << name;
    return s;
}

int main() {
    android::base::InitLogging(nullptr, android::base::LogdLogger(android::base::RADIO));
    ABinderProcess_setThreadPoolMaxThreadCount(4);
    ABinderProcess_startThreadPool();

    auto config = add<RadioConfig>("default");
    auto modem = add<RadioModem>("slot1");
    auto sim = add<RadioSim>("slot1");
    auto network = add<RadioNetwork>("slot1");
    auto voice = add<RadioVoice>("slot1");
    auto messaging = add<RadioMessaging>("slot1");
    add<RadioData>("slot1");

    Modem::get().addListener([=](Event e, const std::vector<uint8_t>& payload) {
        config->onEvent(e);
        modem->onEvent(e);
        sim->onEvent(e, payload);
        network->onEvent(e);
        voice->onEvent(e);
        messaging->onEvent(e, payload);
    });
    Modem::get().start();

    ABinderProcess_joinThreadPool();
    return EXIT_FAILURE;
}
