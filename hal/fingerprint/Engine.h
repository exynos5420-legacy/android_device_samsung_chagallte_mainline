/*
 * SPDX-FileCopyrightText: 2026 The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 *
 * Galaxy Tab S (chagall) VFS61xx swipe sensor: owns /dev/vfsspi, the template
 * database and the trustlet engine, and reports to the active AIDL session.
 */

#pragma once

#include <aidl/android/hardware/biometrics/fingerprint/ISessionCallback.h>
#include <aidl/android/hardware/keymaster/HardwareAuthToken.h>

#include <sqlite3.h>

#include <atomic>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

#include "LockoutTracker.h"

namespace aidl::android::hardware::biometrics::fingerprint {

using ::aidl::android::hardware::keymaster::HardwareAuthToken;

class Engine {
  public:
    static Engine& get();

    bool open();
    bool isOpen() const { return mOpen; }

    // Session binding: the user whose templates are active and its callback.
    void bind(int32_t userId, std::shared_ptr<ISessionCallback> cb);
    void unbind(const std::shared_ptr<ISessionCallback>& cb);

    int64_t generateChallenge();
    void revokeChallenge(int64_t challenge);
    int enroll(const HardwareAuthToken& hat);
    int authenticate(int64_t operationId);
    void cancel();
    std::vector<int32_t> enrollments();
    int remove(const std::vector<int32_t>& ids, std::vector<int32_t>* removed);
    int64_t authenticatorId();
    int64_t invalidateAuthenticatorId();
    void resetLockout();
    LockoutTracker& lockout() { return mLockout; }

    // Engine callbacks (vfs_hal.h), called from the trustlet workers.
    void onError(int legacyError);
    void onAcquired(int legacyInfo);
    void onEnrollProgress(int fid, int remaining);
    void onAuthenticated(int fid);
    void onRejected();
    int dbWrite(bool remove, int fid);
    int snapshot(void* snap, uint8_t* buf, uint32_t len);
    bool snapshotCurrent(const void* snap, int index);

  private:
    Engine() = default;
    void drdyLoop();
    int readTemplates();
    std::string userFile(const char* name) const;
    int64_t loadOrCreateId(const char* name, bool renew);
    void joinWorker();
    std::shared_ptr<ISessionCallback> callback();

    bool mOpen = false;
    sqlite3* mDb = nullptr;
    std::thread mDrdyThread;
    int mStopPipe[2] = {-1, -1};

    std::mutex mLock;  // templates, ids, callback
    std::shared_ptr<ISessionCallback> mCb;
    int32_t mUserId = 0;
    int64_t mChallenge = 0;
    int64_t mOperationId = 0;
    int64_t mSecureUserId = 0;
    int64_t mAuthenticatorId = 0;
    LockoutTracker mLockout;
};

}  // namespace aidl::android::hardware::biometrics::fingerprint
