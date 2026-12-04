/*
 * SPDX-FileCopyrightText: 2026 The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#define LOG_TAG "samsung-rfs"

#include "Rfs.h"

#include <android-base/file.h>
#include <android-base/logging.h>
#include <android-base/unique_fd.h>

#include <fcntl.h>
#include <unistd.h>

#include <cstring>
#include <vector>

namespace android::hardware::radio::samsung::modem {

namespace {

struct __attribute__((packed)) RfsHeader {
    uint32_t length;  // header + data
    uint8_t cmd;
    uint8_t id;
};

enum : uint8_t { NV_READ_ITEM = 0x01, NV_WRITE_ITEM = 0x02 };

void reply(ipc::SipcLink* link, uint8_t cmd, uint8_t id, const std::vector<uint8_t>& data) {
    std::vector<uint8_t> frame(sizeof(RfsHeader) + data.size());
    RfsHeader h{.length = (uint32_t)frame.size(), .cmd = cmd, .id = id};
    memcpy(frame.data(), &h, sizeof(h));
    if (!data.empty()) memcpy(frame.data() + sizeof(h), data.data(), data.size());
    link->write(ipc::CH_RFS_0, frame.data(), frame.size());
}

void put32(std::vector<uint8_t>& v, uint32_t x) {
    for (int i = 0; i < 4; i++) v.push_back(x >> (8 * i));
}

void handle(ipc::SipcLink* link, const std::string& nvPath, const std::vector<uint8_t>& pkt) {
    RfsHeader h;
    memcpy(&h, pkt.data(), sizeof(h));
    const uint8_t* d = pkt.data() + sizeof(h);
    size_t len = pkt.size() - sizeof(h);
    uint32_t offset = 0, size = 0;
    if (len >= 8) {
        memcpy(&offset, d, 4);
        memcpy(&size, d + 4, 4);
    }
    std::vector<uint8_t> out;
    switch (h.cmd) {
        case NV_READ_ITEM: {
            std::vector<uint8_t> buf(size);
            ::android::base::unique_fd nv(open(nvPath.c_str(), O_RDONLY | O_CLOEXEC));
            bool ok = nv >= 0 && size <= 0x100000 &&
                      pread(nv, buf.data(), size, offset) == (ssize_t)size;
            out.push_back(ok ? 1 : 0);
            put32(out, offset);
            put32(out, ok ? size : 0);
            if (ok) out.insert(out.end(), buf.begin(), buf.end());
            LOG(DEBUG) << "NV read 0x" << std::hex << offset << "+" << size << (ok ? "" : " failed");
            break;
        }
        case NV_WRITE_ITEM: {
            ::android::base::unique_fd nv(open(nvPath.c_str(), O_WRONLY | O_CLOEXEC));
            bool ok = nv >= 0 && len >= 8 + size &&
                      pwrite(nv, d + 8, size, offset) == (ssize_t)size && fsync(nv) == 0;
            out.push_back(ok ? 1 : 0);
            put32(out, offset);
            put32(out, ok ? size : 0);
            LOG(DEBUG) << "NV write 0x" << std::hex << offset << "+" << size << (ok ? "" : " failed");
            break;
        }
        default:
            // File operations (0x03..0x17) of the stock Nv class: not needed for
            // normal operation; refuse them.
            LOG(WARNING) << "RFS command 0x" << std::hex << (int)h.cmd << " not supported";
            out.push_back(0);
            break;
    }
    reply(link, h.cmd, h.id, out);
}

}  // namespace

void RfsServer::attach(ipc::SipcLink* link, const std::string& nvPath) {
    link->setHandler(ipc::CH_RFS_0, [link, nvPath](const uint8_t* d, size_t n) {
        if (n < sizeof(RfsHeader)) return;
        handle(link, nvPath, std::vector<uint8_t>(d, d + n));
    });
}

}  // namespace android::hardware::radio::samsung::modem
