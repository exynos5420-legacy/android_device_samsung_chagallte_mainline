/*
 * SPDX-FileCopyrightText: 2016 The CyanogenMod Project
 * SPDX-FileCopyrightText: 2026 The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#define LOG_TAG "fingerprint.chagall"

#include "Engine.h"

#include <android-base/file.h>
#include <android-base/logging.h>
#include <android-base/stringprintf.h>
#include <android-base/strings.h>

#include <aidl/android/hardware/biometrics/fingerprint/AcquiredInfo.h>
#include <aidl/android/hardware/biometrics/fingerprint/Error.h>
#include <aidl/android/hardware/keymaster/HardwareAuthenticatorType.h>

#include <fcntl.h>
#include <poll.h>
#include <stdlib.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>

#include <cstring>

extern "C" {
#include "vfs_hal.h"
#include "vfs_tz.h"
}

#define DATA_DIR "/data/vendor/fingerprint"
#define DB_FILE DATA_DIR "/templates.db"

using ::aidl::android::hardware::keymaster::HardwareAuthenticatorType;
using ::android::base::StringPrintf;

namespace aidl::android::hardware::biometrics::fingerprint {

namespace {

// Legacy fingerprint.h numbering used by the trustlet engine.
constexpr int kLegacyCanceled = 5;

Error toError(int legacy) {
    switch (legacy) {
        case 1: return Error::HW_UNAVAILABLE;
        case 2: return Error::UNABLE_TO_PROCESS;
        case 3: return Error::TIMEOUT;
        case 4: return Error::NO_SPACE;
        case 5: return Error::CANCELED;
        case 6: return Error::UNABLE_TO_REMOVE;
        default: return Error::VENDOR;
    }
}

AcquiredInfo toAcquired(int legacy) {
    switch (legacy) {
        case 0: return AcquiredInfo::GOOD;
        case 1: return AcquiredInfo::PARTIAL;
        case 2: return AcquiredInfo::INSUFFICIENT;
        case 3: return AcquiredInfo::SENSOR_DIRTY;
        case 4: return AcquiredInfo::TOO_SLOW;
        case 5: return AcquiredInfo::TOO_FAST;
        default: return AcquiredInfo::VENDOR;
    }
}

int64_t nowMs() {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

}  // namespace

Engine& Engine::get() {
    static Engine engine;
    return engine;
}

std::shared_ptr<ISessionCallback> Engine::callback() {
    std::lock_guard<std::mutex> lock(mLock);
    return mCb;
}

/* --------------------------------- sensor --------------------------------- */

void Engine::drdyLoop() {
    struct pollfd fds[2] = {
            {.fd = sensor.fd, .events = POLLIN},
            {.fd = mStopPipe[0], .events = POLLIN},
    };
    for (;;) {
        if (poll(fds, 2, -1) < 0) {
            if (errno == EINTR) continue;
            PLOG(ERROR) << "poll /dev/vfsspi";
            return;
        }
        if (fds[1].revents) return;
        if (!(fds[0].revents & POLLIN)) continue;
        uint8_t drdy;
        if (read(sensor.fd, &drdy, 1) != 1) continue;

        int flag = 0;
        vcs_cancel_timeout();
        pthread_mutex_lock(&sensor.lock);
        if (get_tz_state() != STATE_IDLE && get_tz_state() != STATE_CANCEL) sensor.signal = true;
        ioctl(sensor.fd, VFSSPI_IOCTL_SET_DRDY_INT, &flag);
        pthread_cond_signal(&sensor.cond);
        pthread_mutex_unlock(&sensor.lock);
    }
}

bool Engine::open() {
    if (mOpen) return true;

    memset(&tz, 0, sizeof(tz));
    memset(&sensor, 0, sizeof(sensor));
    pthread_mutex_init(&sensor.lock, nullptr);
    pthread_cond_init(&sensor.cond, nullptr);
    pthread_mutex_init(&tz.lock, nullptr);
    pthread_mutex_init(&tz.timeout.lock, nullptr);
    pthread_cond_init(&tz.timeout.cond, nullptr);

    sensor.fd = ::open(SENSOR_FILE_NAME, O_RDWR | O_CLOEXEC);
    if (sensor.fd < 0) {
        PLOG(ERROR) << "open " SENSOR_FILE_NAME;
        return false;
    }
    if (pipe2(mStopPipe, O_CLOEXEC)) {
        PLOG(ERROR) << "pipe";
        return false;
    }
    mDrdyThread = std::thread(&Engine::drdyLoop, this);

    if (sqlite3_open(DB_FILE, &mDb) != SQLITE_OK) {
        LOG(ERROR) << "Opening " DB_FILE " failed";
        return false;
    }

    // Load the trustlet once and open the auth session, as the stock HAL.
    sensor_init();
    vcs_init();
    vcs_uninit();
    vcs_init();
    vcs_start_auth_session();
    vcs_uninit();
    sensor_uninit();

    mOpen = true;
    return true;
}

extern "C" int sensor_init() {
    if (sensor.init) return 0;
    int clock = 65535;
    ioctl(sensor.fd, VFSSPI_IOCTL_POWER_ON);
    ioctl(sensor.fd, VFSSPI_IOCTL_SET_CLK, &clock);
    ioctl(sensor.fd, VFSSPI_IOCTL_DEVICE_RESET);
    ioctl(sensor.fd, VFSSPI_IOCTL_SET_SPI_CONFIGURATION);
    clock = SENSOR_SPI_CLOCK;
    ioctl(sensor.fd, VFSSPI_IOCTL_SET_CLK, &clock);
    sensor.init = true;
    return 0;
}

extern "C" int sensor_uninit() {
    if (!sensor.init) return 0;
    ioctl(sensor.fd, VFSSPI_IOCTL_RESET_SPI_CONFIGURATION);
    ioctl(sensor.fd, VFSSPI_IOCTL_DISABLE_SPI_CLOCK);
    ioctl(sensor.fd, VFSSPI_IOCTL_DEVICE_SUSPEND);
    ioctl(sensor.fd, VFSSPI_IOCTL_POWER_OFF);
    sensor.init = false;
    return 0;
}

extern "C" int sensor_capture_start() {
    int flag = 1;
    return ioctl(sensor.fd, VFSSPI_IOCTL_SET_DRDY_INT, &flag);
}

/* -------------------------------- templates ------------------------------- */

int Engine::readTemplates() {
    std::string cmd = StringPrintf(
            "create table if not exists gid_%d(id integer, data blob, payload blob)", mUserId);
    sqlite3_exec(mDb, cmd.c_str(), nullptr, nullptr, nullptr);

    memset(tz.finger, 0, sizeof(tz.finger));
    cmd = StringPrintf("select id, data, payload from gid_%d", mUserId);
    sqlite3_stmt* stmt;
    if (sqlite3_prepare_v2(mDb, cmd.c_str(), -1, &stmt, nullptr) != SQLITE_OK) {
        LOG(ERROR) << "Reading templates failed";
        return -1;
    }
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        int id = sqlite3_column_int(stmt, 0);
        const void* data = sqlite3_column_blob(stmt, 1);
        const void* payload = sqlite3_column_blob(stmt, 2);
        int rowLen = sqlite3_column_bytes(stmt, 1);
        uint32_t len = 0;
        if (data && rowLen > 0 && rowLen <= FINGER_DATA_MAX_LENGTH)
            len = template_length(static_cast<const uint8_t*>(data), rowLen);
        if (id < 1 || id > MAX_NUM_FINGERS || !payload || len == 0 || len != (uint32_t)rowLen ||
            sqlite3_column_bytes(stmt, 2) != PAYLOAD_MAX_LENGTH) {
            LOG(ERROR) << "Skipping malformed template " << id;
            continue;
        }
        memcpy(tz.finger[id].data, data, len);
        tz.finger[id].data_len = len;
        memcpy(tz.finger[id].payload, payload, PAYLOAD_MAX_LENGTH);
        tz.finger[id].exist = true;
    }
    sqlite3_finalize(stmt);
    return 0;
}

int Engine::dbWrite(bool remove, int fid) {
    std::lock_guard<std::mutex> lock(mLock);
    if (remove) {
        std::string cmd = StringPrintf("delete from gid_%d where id=%d", mUserId, fid);
        if (sqlite3_exec(mDb, cmd.c_str(), nullptr, nullptr, nullptr) != SQLITE_OK) return -1;
        memset(&tz.finger[fid], 0, sizeof(finger_t));
        return 0;
    }
    std::string cmd = StringPrintf(
            "insert into gid_%d(id, data, payload) values(%d, ?, ?)", mUserId, fid);
    sqlite3_stmt* stmt;
    if (sqlite3_prepare_v2(mDb, cmd.c_str(), -1, &stmt, nullptr) != SQLITE_OK) return -1;
    sqlite3_bind_blob(stmt, 1, tz.finger[fid].data, (int)tz.finger[fid].data_len, nullptr);
    sqlite3_bind_blob(stmt, 2, tz.finger[fid].payload, PAYLOAD_MAX_LENGTH, nullptr);
    int ret = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    return ret == SQLITE_DONE ? 0 : -1;
}

int Engine::snapshot(void* s, uint8_t* buf, uint32_t bufLen) {
    auto* snap = static_cast<template_snapshot_t*>(s);
    uint32_t offset = 0;
    memset(snap, 0, sizeof(*snap));
    std::lock_guard<std::mutex> lock(mLock);
    snap->gid = mUserId;
    for (int idx = 1; idx <= MAX_NUM_FINGERS; idx++) {
        finger_t* f = &tz.finger[idx];
        if (!f->exist || f->data_len > bufLen - offset) continue;
        memcpy(&buf[offset], f->data, f->data_len);
        snap->fid[snap->count] = idx;
        snap->offset[snap->count] = offset;
        snap->len[snap->count] = f->data_len;
        memcpy(snap->payload[snap->count], f->payload, PAYLOAD_MAX_LENGTH);
        snap->count++;
        offset += f->data_len;
    }
    return snap->count;
}

bool Engine::snapshotCurrent(const void* s, int index) {
    auto* snap = static_cast<const template_snapshot_t*>(s);
    std::lock_guard<std::mutex> lock(mLock);
    finger_t* f = &tz.finger[snap->fid[index]];
    return (uint32_t)mUserId == snap->gid && f->exist && f->data_len == snap->len[index] &&
           memcmp(f->payload, snap->payload[index], PAYLOAD_MAX_LENGTH) == 0;
}

/* ------------------------------- per user ids ------------------------------ */

std::string Engine::userFile(const char* name) const {
    return StringPrintf(DATA_DIR "/%s_%d", name, mUserId);
}

// 64-bit ids kept in a file per user; renew creates a new random one.
int64_t Engine::loadOrCreateId(const char* name, bool renew) {
    std::string path = userFile(name), content;
    int64_t id = 0;
    if (!renew && ::android::base::ReadFileToString(path, &content))
        id = strtoll(::android::base::Trim(content).c_str(), nullptr, 10);
    if (id == 0) {
        do arc4random_buf(&id, sizeof(id));
        while (id == 0);
        ::android::base::WriteStringToFile(std::to_string(id), path);
    }
    return id;
}

/* --------------------------------- session -------------------------------- */

void Engine::bind(int32_t userId, std::shared_ptr<ISessionCallback> cb) {
    joinWorker();
    std::lock_guard<std::mutex> lock(mLock);
    mCb = cb;
    mUserId = userId;
    readTemplates();
    mAuthenticatorId = loadOrCreateId("authid", false);
    std::string sid;
    mSecureUserId = ::android::base::ReadFileToString(userFile("sid"), &sid)
                            ? strtoll(::android::base::Trim(sid).c_str(), nullptr, 10)
                            : 0;
}

void Engine::unbind(const std::shared_ptr<ISessionCallback>& cb) {
    std::lock_guard<std::mutex> lock(mLock);
    if (mCb == cb) mCb.reset();
}

void Engine::joinWorker() {
    if (get_tz_state() == STATE_IDLE && tz.worker_running) {
        pthread_join(tz.worker, nullptr);
        tz.worker_running = false;
    }
}

int64_t Engine::generateChallenge() {
    int64_t challenge;
    do arc4random_buf(&challenge, sizeof(challenge));
    while (challenge == 0);
    std::lock_guard<std::mutex> lock(mLock);
    mChallenge = challenge;
    return challenge;
}

void Engine::revokeChallenge(int64_t challenge) {
    std::lock_guard<std::mutex> lock(mLock);
    if (mChallenge == challenge) mChallenge = 0;
}

int Engine::enroll(const HardwareAuthToken& hat) {
    {
        std::lock_guard<std::mutex> lock(mLock);
        if (mChallenge == 0 || hat.challenge != mChallenge) {
            LOG(ERROR) << "enroll: auth token does not match the challenge";
            return -EPERM;
        }
        if (hat.userId != mSecureUserId) {
            mSecureUserId = hat.userId;
            ::android::base::WriteStringToFile(std::to_string(mSecureUserId), userFile("sid"));
        }
    }
    joinWorker();
    int idx;
    for (idx = 1; idx <= MAX_NUM_FINGERS && tz.finger[idx].exist; idx++);
    if (idx > MAX_NUM_FINGERS) {
        onError(4 /* NO_SPACE */);
        return -ENOSPC;
    }
    return vcs_start_enroll(this, 60);
}

int Engine::authenticate(int64_t operationId) {
    joinWorker();
    {
        std::lock_guard<std::mutex> lock(mLock);
        mOperationId = operationId;
    }
    return vcs_start_authenticate(this);
}

void Engine::cancel() {
    int flag = 0;
    vcs_cancel_timeout();
    if (get_tz_state() != STATE_IDLE && get_tz_state() != STATE_CANCEL) {
        set_tz_state(STATE_CANCEL);
        ioctl(sensor.fd, VFSSPI_IOCTL_SET_DRDY_INT, &flag);
        pthread_mutex_lock(&sensor.lock);
        pthread_cond_broadcast(&sensor.cond);
        pthread_mutex_unlock(&sensor.lock);
    }
    if (tz.worker_running) {
        pthread_join(tz.worker, nullptr);
        tz.worker_running = false;
    }
    onError(kLegacyCanceled);
}

std::vector<int32_t> Engine::enrollments() {
    std::vector<int32_t> ids;
    std::lock_guard<std::mutex> lock(mLock);
    for (int idx = 1; idx <= MAX_NUM_FINGERS; idx++)
        if (tz.finger[idx].exist) ids.push_back(idx);
    return ids;
}

int Engine::remove(const std::vector<int32_t>& ids, std::vector<int32_t>* removed) {
    for (int32_t id : ids) {
        if (id < 1 || id > MAX_NUM_FINGERS || !tz.finger[id].exist) continue;
        if (dbWrite(true, id)) return -1;
        removed->push_back(id);
    }
    return 0;
}

int64_t Engine::authenticatorId() {
    std::lock_guard<std::mutex> lock(mLock);
    return mAuthenticatorId;
}

int64_t Engine::invalidateAuthenticatorId() {
    std::lock_guard<std::mutex> lock(mLock);
    mAuthenticatorId = loadOrCreateId("authid", true);
    return mAuthenticatorId;
}

void Engine::resetLockout() {
    mLockout.reset(true);
}

/* -------------------------------- reporting ------------------------------- */

void Engine::onError(int legacyError) {
    if (auto cb = callback()) cb->onError(toError(legacyError), 0);
}

void Engine::onAcquired(int legacyInfo) {
    if (auto cb = callback()) cb->onAcquired(toAcquired(legacyInfo), 0);
}

void Engine::onEnrollProgress(int fid, int remaining) {
    if (fid <= 0) return;
    if (auto cb = callback()) cb->onEnrollmentProgress(fid, remaining);
}

void Engine::onAuthenticated(int fid) {
    auto cb = callback();
    if (!cb) return;
    HardwareAuthToken hat;
    {
        std::lock_guard<std::mutex> lock(mLock);
        hat.challenge = mOperationId;
        hat.userId = mSecureUserId;
        hat.authenticatorId = mAuthenticatorId;
    }
    hat.authenticatorType = HardwareAuthenticatorType::FINGERPRINT;
    hat.timestamp.milliSeconds = nowMs();
    mLockout.reset(true);
    cb->onAcquired(AcquiredInfo::GOOD, 0);
    cb->onAuthenticationSucceeded(fid, hat);
}

void Engine::onRejected() {
    auto cb = callback();
    if (!cb) return;
    cb->onAuthenticationFailed();
    mLockout.addFailedAttempt();
    switch (mLockout.getMode()) {
        case LockoutMode::PERMANENT:
            cb->onLockoutPermanent();
            break;
        case LockoutMode::TIMED:
            cb->onLockoutTimed(mLockout.getLockoutTimeLeft());
            break;
        default:
            break;
    }
}

}  // namespace aidl::android::hardware::biometrics::fingerprint

/* --------------------- engine contract (vfs_hal.h) --------------------- */

using ::aidl::android::hardware::biometrics::fingerprint::Engine;

vcs_sensor_t sensor;

static Engine* E(void* vdev) {
    return static_cast<Engine*>(vdev);
}

extern "C" int db_write_to_db(void* vdev, bool remove, int fid) {
    return E(vdev)->dbWrite(remove, fid);
}
extern "C" int db_snapshot_templates(void* vdev, template_snapshot_t* snap, uint8_t* buf,
                                     uint32_t len) {
    return E(vdev)->snapshot(snap, buf, len);
}
extern "C" bool db_snapshot_current(void* vdev, const template_snapshot_t* snap, int index) {
    return E(vdev)->snapshotCurrent(snap, index);
}
extern "C" void send_error_notice(void* vdev, int error) {
    E(vdev)->onError(error);
}
extern "C" void send_acquired_notice(void* vdev, int ret) {
    E(vdev)->onAcquired(ret == 0 ? 0 /* GOOD */ : 2 /* INSUFFICIENT */);
}
extern "C" void send_acquired_info(void* vdev, int info) {
    E(vdev)->onAcquired(info);
}
extern "C" void send_enroll_notice(void* vdev, int fid, int remaining) {
    E(vdev)->onEnrollProgress(fid, remaining);
}
extern "C" void send_authenticated_notice(void* vdev, int fid) {
    E(vdev)->onAuthenticated(fid);
}
extern "C" void send_rejected_notice(void* vdev) {
    E(vdev)->onRejected();
}
