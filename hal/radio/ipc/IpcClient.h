/*
 * SPDX-FileCopyrightText: 2026 The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <condition_variable>
#include <cstdint>
#include <functional>
#include <map>
#include <mutex>
#include <thread>
#include <vector>

#include "Ipc.h"
#include "SipcLink.h"

namespace android::hardware::radio::samsung::ipc {

struct Message {
    uint16_t command;
    uint8_t type;
    uint8_t mseq;
    uint8_t aseq;
    std::vector<uint8_t> data;

    uint8_t u8(size_t off, uint8_t def = 0) const { return off < data.size() ? data[off] : def; }
    uint16_t u16(size_t off) const {
        return off + 1 < data.size() ? data[off] | data[off + 1] << 8 : 0;
    }
    uint32_t u32(size_t off) const { return u16(off) | (uint32_t)u16(off + 2) << 16; }
};

// Result of a request: the RESP frame, or the GEN_PHONE_RES code on error.
struct Reply {
    bool ok = false;           // a RESP (or a successful GEN_PHONE_RES) arrived
    uint16_t phoneRes = 0;     // GEN_PHONE_RES code (0x8000 = success)
    Message msg;               // the RESP frame when there is one
};

using ReplyHandler = std::function<void(const Reply&)>;
using UnsolHandler = std::function<void(const Message&)>;

class IpcClient {
  public:
    // Attach to the FMT channel of the SIPC5 link.
    void attach(SipcLink* link);
    void detach();

    // Fire-and-forget or asynchronous request; handler runs on the reader thread.
    void send(uint16_t command, uint8_t type, std::vector<uint8_t> data = {},
              ReplyHandler handler = nullptr);
    // Synchronous request with timeout (not from the reader thread).
    Reply request(uint16_t command, uint8_t type, std::vector<uint8_t> data = {},
                  int timeoutMs = 10000);

    void setUnsolHandler(UnsolHandler h) { mUnsol = std::move(h); }

  private:
    void onFrame(const uint8_t* data, size_t len);
    SipcLink* mLink = nullptr;
    std::mutex mLock;
    uint8_t mSeq = 0;
    std::map<uint8_t, ReplyHandler> mPending;
    UnsolHandler mUnsol;
};

}  // namespace android::hardware::radio::samsung::ipc
