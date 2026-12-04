/*
 * SPDX-FileCopyrightText: 2026 The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 *
 * SIPC5 link layer over the XMM7160's first CDC-ACM port (upstream cdc_acm):
 * FMT (IPC), RFS and RAW channels are multiplexed in framed packets
 * {cfg = 0xF8 | PAD | EXT | CTRL, ch, len (u16, u32 with EXT), [ctl]}.
 */

#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace android::hardware::radio::samsung::ipc {

enum : uint8_t { CH_FMT_0 = 235, CH_RFS_0 = 245 };

class SipcLink {
  public:
    using Handler = std::function<void(const uint8_t* data, size_t len)>;

    bool open(const std::string& tty);
    void close();
    bool isOpen() const { return mFd >= 0; }
    void setHandler(uint8_t ch, Handler h);
    bool write(uint8_t ch, const void* data, size_t len);

  private:
    void readLoop();
    void parse();
    int mFd = -1;
    int mStop[2] = {-1, -1};
    std::thread mThread;
    std::mutex mWriteLock, mHandlerLock;
    std::map<uint8_t, Handler> mHandlers;
    std::vector<uint8_t> mBuf;
};

}  // namespace android::hardware::radio::samsung::ipc
