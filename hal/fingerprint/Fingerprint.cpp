/*
 * SPDX-FileCopyrightText: 2026 The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#include "Fingerprint.h"

#include "Engine.h"
#include "Session.h"

extern "C" {
#include "vfs_common.h"
}

namespace aidl::android::hardware::biometrics::fingerprint {

using ::aidl::android::hardware::biometrics::common::CommonProps;
using ::aidl::android::hardware::biometrics::common::ComponentInfo;
using ::aidl::android::hardware::biometrics::common::SensorStrength;

ndk::ScopedAStatus Fingerprint::getSensorProps(std::vector<SensorProps>* out) {
    CommonProps common = {
            .sensorId = 0,
            // Template matching runs in the trustlet, but the auth token is
            // not MAC'ed by a TEE keymint: Class 2.
            .sensorStrength = SensorStrength::WEAK,
            .maxEnrollmentsPerUser = MAX_NUM_FINGERS,
            .componentInfo = {{.componentId = "fingerprintSensor",
                               .hardwareVersion = "VFS61xx",
                               .firmwareVersion = "",
                               .serialNumber = "",
                               .softwareVersion = "chagall"}},
    };
    // Swipe sensor in the home button.
    *out = {{.commonProps = common,
             .sensorType = FingerprintSensorType::HOME_BUTTON,
             .sensorLocations = {{}},
             .supportsNavigationGestures = false}};
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus Fingerprint::createSession(int32_t /*sensorId*/, int32_t userId,
                                              const std::shared_ptr<ISessionCallback>& cb,
                                              std::shared_ptr<ISession>* out) {
    if (!Engine::get().isOpen() && !Engine::get().open()) {
        return ndk::ScopedAStatus::fromServiceSpecificError(
                static_cast<int32_t>(Error::HW_UNAVAILABLE));
    }
    *out = ndk::SharedRefBase::make<Session>(userId, cb);
    return ndk::ScopedAStatus::ok();
}

}  // namespace aidl::android::hardware::biometrics::fingerprint
