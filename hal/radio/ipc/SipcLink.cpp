/*
 * SPDX-FileCopyrightText: 2026 The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#define LOG_TAG "samsung-sipc5"

#include "SipcLink.h"

#include <android-base/file.h>
#include <android-base/logging.h>

#include <fcntl.h>
#include <poll.h>
#include <termios.h>
#include <unistd.h>

#include <cstring>

namespace android::hardware::radio::samsung::ipc {

namespace {
constexpr uint8_t CFG_START = 0xf8;
constexpr uint8_t CFG_START_MASK = 0xf8;
constexpr uint8_t HDR_PAD = 0x4, HDR_EXT = 0x2, HDR_CTRL = 0x1;

size_t hdrLen(uint8_t cfg) {
    if (cfg & HDR_EXT) return 6;
    if (cfg & HDR_CTRL) return 5;
    return 4;
}
}  // namespace

bool SipcLink::open(const std::string& tty) {
    mFd = ::open(tty.c_str(), O_RDWR | O_NOCTTY | O_CLOEXEC);
    if (mFd < 0) {
        PLOG(ERROR) << "open " << tty;
        return false;
    }
    struct termios t;
    if (!tcgetattr(mFd, &t)) {
        cfmakeraw(&t);
        t.c_cflag |= CLOCAL | CREAD;
        t.c_cflag &= ~CRTSCTS;
        tcsetattr(mFd, TCSANOW, &t);
    }
    pipe2(mStop, O_CLOEXEC);
    mBuf.clear();
    mThread = std::thread(&SipcLink::readLoop, this);
    LOG(INFO) << "SIPC5 link on " << tty;
    return true;
}

void SipcLink::close() {
    if (mFd < 0) return;
    char c = 0;
    ::write(mStop[1], &c, 1);
    if (mThread.joinable()) mThread.join();
    ::close(mFd);
    ::close(mStop[0]);
    ::close(mStop[1]);
    mFd = -1;
}

void SipcLink::setHandler(uint8_t ch, Handler h) {
    std::lock_guard<std::mutex> lock(mHandlerLock);
    mHandlers[ch] = std::move(h);
}

bool SipcLink::write(uint8_t ch, const void* data, size_t len) {
    bool ext = len + 4 > 0xffff;
    size_t hl = ext ? 6 : 4;
    size_t total = hl + len;
    size_t pad = (4 - total % 4) % 4;
    std::vector<uint8_t> f(total + pad, 0);
    f[0] = CFG_START | (pad ? HDR_PAD : 0) | (ext ? HDR_EXT : 0);
    f[1] = ch;
    if (ext) {
        uint32_t l = total;
        memcpy(&f[2], &l, 4);
    } else {
        uint16_t l = total;
        memcpy(&f[2], &l, 2);
    }
    memcpy(&f[hl], data, len);
    std::lock_guard<std::mutex> lock(mWriteLock);
    if (mFd < 0 || !::android::base::WriteFully(mFd, f.data(), f.size())) {
        PLOG(ERROR) << "SIPC5 write ch " << (int)ch;
        return false;
    }
    return true;
}

void SipcLink::parse() {
    for (;;) {
        // Resynchronise on a valid config byte.
        size_t skip = 0;
        while (skip < mBuf.size() && (mBuf[skip] & CFG_START_MASK) != CFG_START) skip++;
        if (skip) {
            LOG(WARNING) << "SIPC5: skipped " << skip << " bytes";
            mBuf.erase(mBuf.begin(), mBuf.begin() + skip);
        }
        if (mBuf.size() < 4) return;
        uint8_t cfg = mBuf[0], ch = mBuf[1];
        size_t hl = hdrLen(cfg);
        if (mBuf.size() < hl) return;
        size_t total;
        if (cfg & HDR_EXT) {
            uint32_t l;
            memcpy(&l, &mBuf[2], 4);
            total = l;
        } else {
            uint16_t l;
            memcpy(&l, &mBuf[2], 2);
            total = l;
        }
        if (total < hl || total > 0x200000) {
            LOG(ERROR) << "SIPC5: bad length " << total;
            mBuf.erase(mBuf.begin());
            continue;
        }
        size_t frame = total + ((cfg & HDR_PAD) ? (4 - total % 4) % 4 : 0);
        if (mBuf.size() < frame) return;
        Handler h;
        {
            std::lock_guard<std::mutex> lock(mHandlerLock);
            auto it = mHandlers.find(ch);
            if (it != mHandlers.end()) h = it->second;
        }
        if (h)
            h(&mBuf[hl], total - hl);
        else
            LOG(DEBUG) << "SIPC5: no handler for ch " << (int)ch;
        mBuf.erase(mBuf.begin(), mBuf.begin() + frame);
    }
}

void SipcLink::readLoop() {
    uint8_t buf[16384];
    struct pollfd fds[2] = {{.fd = mFd, .events = POLLIN}, {.fd = mStop[0], .events = POLLIN}};
    for (;;) {
        if (poll(fds, 2, -1) < 0) {
            if (errno == EINTR) continue;
            return;
        }
        if (fds[1].revents) return;
        if (fds[0].revents & (POLLHUP | POLLERR)) {
            LOG(ERROR) << "SIPC5: tty hung up";
            return;
        }
        ssize_t n = read(mFd, buf, sizeof(buf));
        if (n <= 0) {
            if (n < 0 && errno == EINTR) continue;
            PLOG(ERROR) << "SIPC5 read";
            return;
        }
        mBuf.insert(mBuf.end(), buf, buf + n);
        parse();
    }
}

}  // namespace android::hardware::radio::samsung::ipc
