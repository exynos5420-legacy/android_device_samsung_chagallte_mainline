/*
 * SPDX-FileCopyrightText: 2026 The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#include <android-base/logging.h>
#include <android/binder_manager.h>
#include <android/binder_process.h>

#include "Engine.h"
#include "Fingerprint.h"

using ::aidl::android::hardware::biometrics::fingerprint::Engine;
using ::aidl::android::hardware::biometrics::fingerprint::Fingerprint;

int main() {
    ABinderProcess_setThreadPoolMaxThreadCount(0);
    if (!Engine::get().open()) LOG(ERROR) << "VFS61xx sensor not available yet";

    auto fingerprint = ndk::SharedRefBase::make<Fingerprint>();
    const std::string instance = std::string(Fingerprint::descriptor) + "/default";
    CHECK_EQ(AServiceManager_addService(fingerprint->asBinder().get(), instance.c_str()),
             STATUS_OK);
    ABinderProcess_joinThreadPool();
    return EXIT_FAILURE;
}
