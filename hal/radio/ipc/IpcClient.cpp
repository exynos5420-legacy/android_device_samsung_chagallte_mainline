/*
 * SPDX-FileCopyrightText: 2026 The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#define LOG_TAG "samsung-ipc"

#include "IpcClient.h"

#include <android-base/logging.h>
#include <android-base/stringprintf.h>

#include <fcntl.h>
#include <poll.h>
#include <unistd.h>

#include <cstring>
#include <future>

namespace android::hardware::radio::samsung::ipc {

static std::string hex(const std::vector<uint8_t>& d, size_t max = 32) {
    std::string s;
    for (size_t i = 0; i < d.size() && i < max; i++) s += ::android::base::StringPrintf("%02x", d[i]);
    if (d.size() > max) s += "..";
    return s;
}

void IpcClient::attach(SipcLink* link) {
    mLink = link;
    link->setHandler(CH_FMT_0, [this](const uint8_t* d, size_t n) { onFrame(d, n); });
}

void IpcClient::detach() {
    if (mLink) mLink->setHandler(CH_FMT_0, nullptr);
    mLink = nullptr;
    std::map<uint8_t, ReplyHandler> pending;
    {
        std::lock_guard<std::mutex> lock(mLock);
        pending.swap(mPending);
    }
    for (auto& [seq, h] : pending)
        if (h) h(Reply{});
}

void IpcClient::send(uint16_t command, uint8_t type, std::vector<uint8_t> data,
                     ReplyHandler handler) {
    std::vector<uint8_t> frame(sizeof(Header) + data.size());
    Header h{};
    h.length = frame.size();
    h.group = command >> 8;
    h.index = command & 0xff;
    h.type = type;
    {
        std::lock_guard<std::mutex> lock(mLock);
        // 0xff is reserved for unsolicited frames
        if (++mSeq == 0xff) mSeq = 1;
        h.mseq = mSeq;
        if (handler) mPending[h.mseq] = std::move(handler);
    }
    memcpy(frame.data(), &h, sizeof(h));
    if (!data.empty()) memcpy(frame.data() + sizeof(h), data.data(), data.size());
    LOG(VERBOSE) << ::android::base::StringPrintf("TX %04x t%d s%d ", command, type, h.mseq)
                 << hex(data);
    if (!mLink || !mLink->write(CH_FMT_0, frame.data(), frame.size())) {
        PLOG(ERROR) << "IPC write " << std::hex << command;
        std::lock_guard<std::mutex> lock(mLock);
        auto it = mPending.find(h.mseq);
        if (it != mPending.end()) {
            auto cb = std::move(it->second);
            mPending.erase(it);
            if (cb) cb(Reply{});
        }
    }
}

Reply IpcClient::request(uint16_t command, uint8_t type, std::vector<uint8_t> data,
                         int timeoutMs) {
    auto p = std::make_shared<std::promise<Reply>>();
    auto f = p->get_future();
    send(command, type, std::move(data), [p](const Reply& r) { p->set_value(r); });
    if (f.wait_for(std::chrono::milliseconds(timeoutMs)) != std::future_status::ready) {
        LOG(ERROR) << "IPC request " << std::hex << command << " timed out";
        return Reply{};
    }
    return f.get();
}

void IpcClient::onFrame(const uint8_t* buf, size_t n) {
    {
        if (n < sizeof(Header)) return;
        Header h;
        memcpy(&h, buf, sizeof(h));
        Message m{.command = (uint16_t)(h.group << 8 | h.index), .type = h.type,
                  .mseq = h.mseq, .aseq = h.aseq};
        size_t len = std::min<size_t>(h.length, n);
        if (len > sizeof(Header)) m.data.assign(buf + sizeof(Header), buf + len);
        LOG(VERBOSE) << ::android::base::StringPrintf("RX %04x t%d a%d ", m.command, m.type, m.aseq)
                     << hex(m.data);

        bool solicited = (m.type == RESP || m.command == GEN_PHONE_RES) && m.aseq != 0xff;
        if (solicited) {
            ReplyHandler cb;
            {
                std::lock_guard<std::mutex> lock(mLock);
                auto it = mPending.find(m.aseq);
                if (it != mPending.end()) {
                    cb = std::move(it->second);
                    mPending.erase(it);
                }
            }
            if (cb) {
                Reply r;
                if (m.command == GEN_PHONE_RES) {
                    // data: {group, index, type, u16 code}
                    r.phoneRes = m.u16(3);
                    r.ok = r.phoneRes == 0x8000;  // IPC_GEN_PHONE_RES_CODE_SUCCESS
                } else {
                    r.ok = true;
                }
                r.msg = std::move(m);
                cb(r);
                return;
            }
        }
        if (mUnsol) mUnsol(m);
    }
}

}  // namespace android::hardware::radio::samsung::ipc
