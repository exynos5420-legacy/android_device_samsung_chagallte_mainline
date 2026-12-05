/*
 * SPDX-FileCopyrightText: 2026 The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#define LOG_TAG "fingerprint.chagall"

#include "Session.h"

#include <android-base/logging.h>

#include "CancellationSignal.h"
#include "Engine.h"

namespace aidl::android::hardware::biometrics::fingerprint {

using ndk::ScopedAStatus;

Session::Session(int32_t userId, std::shared_ptr<ISessionCallback> cb)
    : mUserId(userId), mCb(cb) {
    Engine::get().bind(userId, cb);
}

ScopedAStatus Session::generateChallenge() {
    mCb->onChallengeGenerated(Engine::get().generateChallenge());
    return ScopedAStatus::ok();
}

ScopedAStatus Session::revokeChallenge(int64_t challenge) {
    Engine::get().revokeChallenge(challenge);
    mCb->onChallengeRevoked(challenge);
    return ScopedAStatus::ok();
}

ScopedAStatus Session::enroll(const HardwareAuthToken& hat,
                              std::shared_ptr<ICancellationSignal>* out) {
    int ret = Engine::get().enroll(hat);
    if (ret) {
        LOG(ERROR) << "enroll failed: " << ret;
        if (ret != -ENOSPC) mCb->onError(Error::UNABLE_TO_PROCESS, 0);
    }
    *out = ndk::SharedRefBase::make<CancellationSignal>(this);
    return ScopedAStatus::ok();
}

ScopedAStatus Session::authenticate(int64_t operationId,
                                    std::shared_ptr<ICancellationSignal>* out) {
    LockoutMode mode = Engine::get().lockout().getMode();
    if (mode == LockoutMode::PERMANENT) {
        mCb->onLockoutPermanent();
    } else if (mode == LockoutMode::TIMED) {
        mCb->onLockoutTimed(Engine::get().lockout().getLockoutTimeLeft());
    } else if (Engine::get().authenticate(operationId)) {
        LOG(ERROR) << "authenticate failed";
        mCb->onError(Error::UNABLE_TO_PROCESS, 0);
    }
    *out = ndk::SharedRefBase::make<CancellationSignal>(this);
    return ScopedAStatus::ok();
}

ScopedAStatus Session::detectInteraction(std::shared_ptr<ICancellationSignal>* out) {
    mCb->onError(Error::UNABLE_TO_PROCESS, 0);
    *out = nullptr;
    return ScopedAStatus::ok();
}

ScopedAStatus Session::enumerateEnrollments() {
    mCb->onEnrollmentsEnumerated(Engine::get().enrollments());
    return ScopedAStatus::ok();
}

ScopedAStatus Session::removeEnrollments(const std::vector<int32_t>& enrollmentIds) {
    std::vector<int32_t> removed;
    if (Engine::get().remove(enrollmentIds, &removed)) {
        mCb->onError(Error::UNABLE_TO_REMOVE, 0);
    }
    mCb->onEnrollmentsRemoved(removed);
    return ScopedAStatus::ok();
}

ScopedAStatus Session::getAuthenticatorId() {
    mCb->onAuthenticatorIdRetrieved(Engine::get().authenticatorId());
    return ScopedAStatus::ok();
}

ScopedAStatus Session::invalidateAuthenticatorId() {
    mCb->onAuthenticatorIdInvalidated(Engine::get().invalidateAuthenticatorId());
    return ScopedAStatus::ok();
}

ScopedAStatus Session::resetLockout(const HardwareAuthToken& /*hat*/) {
    Engine::get().resetLockout();
    mCb->onLockoutCleared();
    return ScopedAStatus::ok();
}

ScopedAStatus Session::close() {
    Engine::get().unbind(mCb);
    mCb->onSessionClosed();
    return ScopedAStatus::ok();
}

ScopedAStatus Session::cancel() {
    Engine::get().cancel();
    return ScopedAStatus::ok();
}

// Swipe sensor: no pointer, UI or display-touch handling.
ScopedAStatus Session::onPointerDown(int32_t, int32_t, int32_t, float, float) {
    return ScopedAStatus::ok();
}
ScopedAStatus Session::onPointerUp(int32_t) {
    return ScopedAStatus::ok();
}
ScopedAStatus Session::onUiReady() {
    return ScopedAStatus::ok();
}
ScopedAStatus Session::authenticateWithContext(int64_t operationId, const OperationContext&,
                                               std::shared_ptr<ICancellationSignal>* out) {
    return authenticate(operationId, out);
}
ScopedAStatus Session::enrollWithContext(const HardwareAuthToken& hat, const OperationContext&,
                                         std::shared_ptr<ICancellationSignal>* out) {
    return enroll(hat, out);
}
ScopedAStatus Session::detectInteractionWithContext(const OperationContext&,
                                                    std::shared_ptr<ICancellationSignal>* out) {
    return detectInteraction(out);
}
ScopedAStatus Session::onPointerDownWithContext(const PointerContext&) {
    return ScopedAStatus::ok();
}
ScopedAStatus Session::onPointerUpWithContext(const PointerContext&) {
    return ScopedAStatus::ok();
}
ScopedAStatus Session::onContextChanged(const OperationContext&) {
    return ScopedAStatus::ok();
}
ScopedAStatus Session::onPointerCancelWithContext(const PointerContext&) {
    return ScopedAStatus::ok();
}
ScopedAStatus Session::setIgnoreDisplayTouches(bool) {
    return ScopedAStatus::ok();
}

}  // namespace aidl::android::hardware::biometrics::fingerprint
