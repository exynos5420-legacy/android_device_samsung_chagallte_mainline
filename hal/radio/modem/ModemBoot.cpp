/*
 * SPDX-FileCopyrightText: 2026 The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#define LOG_TAG "xmm7160-boot"

#include <android-base/properties.h>
#include <string>
#include "ModemBoot.h"

#include <android-base/file.h>
#include <android-base/logging.h>
#include <android-base/strings.h>
#include <android-base/unique_fd.h>

#include <dirent.h>
#include <fcntl.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <cstring>
#include <memory>

namespace android::hardware::radio::samsung::modem {

using ::android::base::unique_fd;

namespace {
constexpr size_t kTocSize = 0x200;
constexpr size_t kTocEntry = 0x20;
constexpr size_t kChunk = 0x4000;       // WRITE_BLOCK payload
constexpr size_t kEblChunk = 0x2000;
constexpr uint8_t kPsiMagic = 0x30;
constexpr uint8_t kTxEbl[8] = {0x00, 0x00, 0x00, 0x00, 0x02, 0x00, 0x02, 0x00};

enum : uint16_t {
    CMD_SET_PORT_CONFIG = 0x86,
    CMD_SEC_START = 0x204,
    CMD_SEC_END = 0x205,
    CMD_HW_RESET = 0x208,
    CMD_FLASH_SET_ADDRESS = 0x802,
    CMD_FLASH_WRITE_BLOCK = 0x804,
};
constexpr uint32_t kHwResetMagic = 0x111001;
constexpr const char* kLinkDown = "/sys/devices/platform/modem/link_down";
}  // namespace

ModemBoot::ModemBoot(std::string radio, std::string nvPath)
    : mRadio(std::move(radio)), mNvPath(std::move(nvPath)) {}

/* ------------------------------- firmware -------------------------------- */

bool ModemBoot::readToc() {
    unique_fd fd(open(mRadio.c_str(), O_RDONLY | O_CLOEXEC));
    uint8_t toc[kTocSize];
    if (fd < 0 || !::android::base::ReadFully(fd, toc, sizeof(toc))) {
        PLOG(ERROR) << "Reading the TOC of " << mRadio;
        return false;
    }
    mToc.clear();
    for (size_t i = 0; i < kTocSize; i += kTocEntry) {
        char name[13] = {};
        memcpy(name, toc + i, 12);
        if (!name[0]) continue;
        TocEntry e;
        e.name = name;
        memcpy(&e.offset, toc + i + 12, 4);
        memcpy(&e.address, toc + i + 16, 4);
        memcpy(&e.size, toc + i + 20, 4);
        mToc.push_back(e);
    }
    // MAIN and LTE carry no size: they end where their secure package starts.
    // The OFFSET entries describe something else and overlap MAIN; skip them.
    for (auto& e : mToc) {
        if (e.size) continue;
        const TocEntry* next = nullptr;
        for (auto& n : mToc)
            if (n.name != "OFFSET" && n.offset > e.offset && (!next || n.offset < next->offset))
                next = &n;
        if (next) e.size = next->offset - e.offset;
    }
    for (auto& e : mToc)
        LOG(INFO) << "TOC " << e.name << " off 0x" << std::hex << e.offset << " addr 0x"
                  << e.address << " size 0x" << e.size;
    return entry("PSIRAM") && entry("EBL") && entry("MAIN") && entry("SECPACK");
}

const TocEntry* ModemBoot::entry(const char* name) const {
    for (auto& e : mToc)
        if (e.name == name) return &e;
    return nullptr;
}

bool ModemBoot::readImage(const TocEntry& e, std::vector<uint8_t>* out, uint32_t size) {
    unique_fd fd(open(mRadio.c_str(), O_RDONLY | O_CLOEXEC));
    out->resize(size ? size : e.size);
    if (fd < 0 || pread(fd, out->data(), out->size(), e.offset) != (ssize_t)out->size()) {
        PLOG(ERROR) << "Reading " << e.name;
        return false;
    }
    return true;
}

// The modem's NV lives in /efs; a missing file is created from the default in
// the firmware image (as the stock cbd does). An existing file is never
// overwritten here.
bool ModemBoot::loadNv(std::vector<uint8_t>* out) {
    std::string data;
    if (::android::base::ReadFileToString(mNvPath, &data) && !data.empty()) {
        out->assign(data.begin(), data.end());
        return true;
    }
    const TocEntry* nv = entry("NV");
    if (!nv || !readImage(*nv, out)) return false;
    LOG(WARNING) << mNvPath << " missing: creating it from the firmware default";
    if (!::android::base::WriteStringToFile(std::string(out->begin(), out->end()), mNvPath, 0660,
                                            getuid(), getgid()))
        PLOG(ERROR) << "Writing " << mNvPath;
    return true;
}

/* --------------------------------- link ---------------------------------- */

bool ModemBoot::writeAll(const void* data, size_t len) {
    return mUsb.write(data, len);
}

bool ModemBoot::readAll(void* data, size_t len, int timeoutMs) {
    return mUsb.read(data, len, timeoutMs);
}

bool ModemBoot::readAck(uint16_t expected, int timeoutMs) {
    // Like the stock cbd: skip other words, at most 40 reads.
    for (int i = 0; i < 40; i++) {
        uint16_t ack = 0;
        if (!readAll(&ack, sizeof(ack), timeoutMs)) return false;
        if (ack == expected) return true;
        LOG(WARNING) << "ack 0x" << std::hex << ack << " while waiting for 0x" << expected;
    }
    LOG(ERROR) << "no ack 0x" << std::hex << expected;
    return false;
}

// Boot ROM, and the PSI after it re-enumerates.
bool ModemBoot::openBootDevice(int timeoutMs) {
    if (mUsb.open({{0x8087, 0x0716}, {0x058b, 0x0041}, {0x8087, 0x07ef}}, timeoutMs)) return true;
    LOG(ERROR) << "Modem boot USB device did not appear";
    return false;
}

/* ------------------------------ boot stages ------------------------------ */

bool ModemBoot::sendPsi() {
    const TocEntry* e = entry("PSIRAM");
    std::vector<uint8_t> psi;
    if (!readImage(*e, &psi)) return false;

    // Boot ROM handshake: "AT" twice, then ack, chip id and boot info.
    if (!writeAll("AT", 2) || !writeAll("AT", 2)) return false;
    uint8_t ack;
    if (!readAll(&ack, 1)) return false;
    if (ack != 0xf0 && ack != 0xf1) {
        LOG(ERROR) << "boot ROM ack 0x" << std::hex << (int)ack;
        return false;
    }
    if (!readAll(&mChipId, 1)) return false;
    uint8_t info[26];
    if (!readAll(info, sizeof(info))) return false;
    {
        std::string hex;
        for (uint8_t b : info) {
            char s[4];
            snprintf(s, sizeof(s), "%02x ", b);
            hex += s;
        }
        LOG(INFO) << "boot ROM ack 0x" << std::hex << (int)ack << " chip id 0x" << (int)mChipId
                  << " info " << hex;
    }

    uint32_t len = psi.size();
    uint8_t head[4] = {kPsiMagic, (uint8_t)len, (uint8_t)(len >> 8),
                       (uint8_t)((mChipId == 0x1a || mChipId == 0x1c) ? len >> 16 : 0xff)};
    uint8_t crc = 0;
    for (uint8_t b : psi) crc ^= b;
    if (!writeAll(head, sizeof(head)) || !writeAll(psi.data(), psi.size()) ||
        !writeAll(&crc, 1))
        return false;

    // The PSI reports 0x01 followed by 0x01/0x10 once it runs, then 0x01dd.
    uint8_t prev = 0, cur = 0;
    for (int i = 0; i < 40; i++) {
        if (!readAll(&cur, 1)) return false;
        LOG(INFO) << "PSI byte 0x" << std::hex << (int)cur;
        if (prev == 0x01 && (cur == 0x01 || cur == 0x10)) break;
        prev = cur;
    }
    // The stock cbd waits for 0xdd01; this PSI answers 0xaa00 like the
    // XMM626 one in libsamsung-ipc. Accept either, skip anything else.
    mPsiAck = 0;
    for (int i = 0; i < 40 && !mPsiAck; i++) {
        uint16_t w = 0;
        if (!readAll(&w, sizeof(w))) return false;
        if (w == 0xdd01 || w == 0xaa00) mPsiAck = w;
        else LOG(INFO) << "PSI word 0x" << std::hex << w;
    }
    if (!mPsiAck) {
        LOG(ERROR) << "PSI did not ack";
        return false;
    }
    LOG(INFO) << "PSI running, ack 0x" << std::hex << mPsiAck;
    return true;
}

bool ModemBoot::sendEbl() {
    std::vector<uint8_t> ebl;
    if (!readImage(*entry("EBL"), &ebl)) return false;

    // After a 0xdd01 PSI the stock cbd sends TX_EBL and waits for 0xaa00; a
    // PSI that already sent 0xaa00 takes the EBL size directly (XMM626).
    if (mPsiAck != 0xaa00 && (!writeAll(kTxEbl, sizeof(kTxEbl)) || !readAck(0xaa00)))
        return false;
    LOG(INFO) << "EBL size 0x" << std::hex << ebl.size();
    uint32_t len = ebl.size();
    if (!writeAll(&len, 4) || !readAck(0xcccc)) return false;
    for (size_t off = 0; off < ebl.size(); off += kEblChunk)
        if (!writeAll(ebl.data() + off, std::min(kEblChunk, ebl.size() - off))) return false;
    uint8_t crc = 0;
    for (uint8_t b : ebl) crc ^= b;
    if (!writeAll(&crc, 1)) return false;
    // Stock expects 0xa552 for chip 0x1c, 0xa558 for 0x1a, 0xa551 otherwise and
    // 0xa554 in its boot mode 2; the T805 EBL answers 0xa554. Accept any 0xa55x.
    uint16_t ack = 0;
    for (int i = 0; i < 40 && (ack & 0xfff0) != 0xa550; i++)
        if (!readAll(&ack, sizeof(ack))) return false;
    if ((ack & 0xfff0) != 0xa550) {
        LOG(ERROR) << "no EBL ack";
        return false;
    }
    LOG(INFO) << "EBL ack 0x" << std::hex << ack;

    // The EBL reports its port configuration; it is sent back as is.
    uint8_t config[0x4c];
    if (!readAll(config, sizeof(config))) return false;
    if (!command(CMD_SET_PORT_CONFIG, config, sizeof(config))) return false;
    LOG(INFO) << "EBL running";
    return true;
}

// EBL command: {u16 checksum, u16 cmd, u32 len, data} padded to the block
// size; the reply echoes cmd and carries a block of data.
bool ModemBoot::command(uint16_t cmd, const void* data, size_t len, bool readReply) {
    size_t frameLen = cmd == CMD_SET_PORT_CONFIG ? 0x808 : 0x4008;
    std::vector<uint8_t> frame(frameLen, 0);
    uint16_t sum = cmd + (uint16_t)len;
    auto* d = static_cast<const uint8_t*>(data);
    for (size_t i = 0; i < len; i++) sum += d[i];
    memcpy(&frame[0], &sum, 2);
    memcpy(&frame[2], &cmd, 2);
    uint32_t l = len;
    memcpy(&frame[4], &l, 4);
    if (len) memcpy(&frame[8], data, len);
    if (!writeAll(frame.data(), frame.size())) return false;
    if (!readReply || cmd == CMD_HW_RESET || cmd == CMD_FLASH_WRITE_BLOCK) return true;

    uint8_t head[8];
    if (!readAll(head, sizeof(head), 20000)) return false;
    uint16_t rcmd;
    memcpy(&rcmd, &head[2], 2);
    if (rcmd != cmd) {
        LOG(ERROR) << "EBL reply cmd 0x" << std::hex << rcmd << " for 0x" << cmd;
        return false;
    }
    std::vector<uint8_t> payload(cmd == CMD_SET_PORT_CONFIG ? 0x800 : 0x4000);
    if (!readAll(payload.data(), payload.size(), 20000)) return false;
    std::string hex;
    for (int i = 0; i < 16; i++) {
        char b[4];
        snprintf(b, sizeof(b), "%02x ", payload[i]);
        hex += b;
    }
    uint32_t rlen;
    memcpy(&rlen, &head[4], 4);
    LOG(INFO) << "EBL reply 0x" << std::hex << cmd << " len 0x" << rlen << ": " << hex;
    return true;
}

bool ModemBoot::flash(uint32_t address, const std::vector<uint8_t>& image) {
    if (!command(CMD_FLASH_SET_ADDRESS, &address, 4)) return false;
    size_t seen = mUsb.pending().size();
    for (size_t off = 0; off < image.size(); off += kChunk) {
        if (!command(CMD_FLASH_WRITE_BLOCK, image.data() + off, std::min(kChunk, image.size() - off))) {
            LOG(ERROR) << "write block failed at 0x" << std::hex << off << " of 0x" << image.size();
            return false;
        }
        // bring-up: see whether the EBL answers write blocks
        if (mUsb.poll(1) != seen) {
            const auto& p = mUsb.pending();
            std::string hex;
            for (size_t i = seen; i < p.size() && i < seen + 16; i++) {
                char b[4];
                snprintf(b, sizeof(b), "%02x ", p[i]);
                hex += b;
            }
            LOG(WARNING) << "EBL sent " << std::dec << p.size() - seen << " bytes after block at 0x"
                         << std::hex << off << ": " << hex;
            seen = p.size();
        }
        if (off % 0x100000 == 0) LOG(INFO) << "flash 0x" << std::hex << address + off;
    }
    return true;
}

// SEC_START with the secure package, the image(s), SEC_END.
bool ModemBoot::secure(const TocEntry* secpack, const TocEntry* image,
                       const std::vector<uint8_t>* extra) {
    std::vector<uint8_t> pack, data;
    if (!readImage(*secpack, &pack) || pack.size() != 0x800) {
        LOG(ERROR) << secpack->name << " is not a 0x800 secure package";
        return false;
    }
    // The secure package ends with a load table at 0x780 of 16-byte entries
    // {address, region size, length, flags}; the signed length of the image
    // is there (MAIN has no size in the TOC and must not run past it).
    uint32_t len = 0;
    for (size_t o = 0x780; o + 16 <= pack.size(); o += 16) {
        uint32_t a, l;
        memcpy(&a, &pack[o], 4);
        memcpy(&l, &pack[o + 8], 4);
        if (a == image->address && l) { len = l; break; }
    }
    if (!len) len = image->size;
    LOG(INFO) << image->name << " length 0x" << std::hex << len;
    if (!command(CMD_SEC_START, pack.data(), pack.size())) return false;
    if (!readImage(*image, &data, len) || !flash(image->address, data)) return false;
    if (extra) {
        const TocEntry* nv = entry("NV");
        if (!nv || !flash(nv->address, *extra)) return false;
    }
    uint16_t end = 0;
    return command(CMD_SEC_END, &end, 2);
}

/* --------------------------------- boot ---------------------------------- */

// The kernel modem driver exposes power as a WWAN rfkill switch.
bool ModemBoot::setPower(bool on) {
    std::unique_ptr<DIR, int (*)(DIR*)> d(opendir("/sys/class/rfkill"), closedir);
    struct dirent* e;
    while (d && (e = readdir(d.get()))) {
        std::string base = std::string("/sys/class/rfkill/") + e->d_name, type;
        if (!::android::base::ReadFileToString(base + "/type", &type) ||
            ::android::base::Trim(type) != "wwan")
            continue;
        // Block, then unblock: a full power cycle into the boot ROM.
        bool ok = ::android::base::WriteStringToFile("0", base + "/state");
        if (on) {
            usleep(500000);
            ok = ::android::base::WriteStringToFile("1", base + "/state");
        }
        return ok;
    }
    LOG(ERROR) << "No WWAN rfkill: modem driver missing";
    return false;
}

bool ModemBoot::mainFirmwarePresent() {
    std::unique_ptr<DIR, int (*)(DIR*)> d(opendir("/sys/bus/usb/devices"), closedir);
    struct dirent* e;
    while (d && (e = readdir(d.get()))) {
        std::string base = std::string("/sys/bus/usb/devices/") + e->d_name, vid, pid;
        if (::android::base::ReadFileToString(base + "/idVendor", &vid) &&
            ::android::base::ReadFileToString(base + "/idProduct", &pid) &&
            isMainFirmware(strtoul(vid.c_str(), nullptr, 16), strtoul(pid.c_str(), nullptr, 16)))
            return true;
    }
    return false;
}

bool ModemBoot::boot() {
    if (!readToc()) return false;
    std::vector<uint8_t> nv;
    if (!loadNv(&nv)) return false;
    if (!setPower(true)) return false;

    bool ok = openBootDevice(10000) && sendPsi();
    // The PSI re-enumerates with its own USB stack.
    if (ok) {
        mUsb.close();
        ok = openBootDevice(10000) && sendEbl();
    }
    // Stock cbd, modem type 2 (XMM7160) over HSIC: after the EBL and its port
    // config there is no host-driven download ("Send Main ----, 0x2" skips
    // it); the CP raises HOST_WAKEUP and the AP cycles the link (kernel driver)
    // for the re-enumeration. The XMM626x-style push below stays available.
    const bool push = ::android::base::GetBoolProperty("persist.vendor.radio.xmm_push", true);
    if (ok && push) ok = secure(entry("SECPACK"), entry("MAIN"), &nv);
    if (ok && push && entry("LTE") && entry("LTESECPACK"))
        ok = secure(entry("LTESECPACK"), entry("LTE"), nullptr);
    if (ok && !push) {
        // After SetPortConf the EBL comes back with its new USB config: a
        // bus reset makes the host re-read the descriptors.
        usleep(300000);
        LOG(INFO) << "EBL done, port reset for the re-enumeration";
        mUsb.reset();
        mUsb.close();
        if (::android::base::GetBoolProperty("persist.vendor.radio.xmm_cycle", false)) {
            usleep(8000000);
            if (!::android::base::WriteStringToFile("1", kLinkDown))
                PLOG(WARNING) << "Writing " << kLinkDown;
        }
    } else if (ok) {
        uint32_t magic = kHwResetMagic;
        ok = command(CMD_HW_RESET, &magic, 4, false);
        // HSIC cannot see the CP leave: tear the link down from the host
        // side while the CP is still up, or its main firmware never enumerates.
        if (ok && ::android::base::GetBoolProperty("persist.vendor.radio.xmm_linkdown", false) &&
            !::android::base::WriteStringToFile("1", kLinkDown))
            PLOG(WARNING) << "Writing " << kLinkDown;
    }
    mUsb.close();
    // The main firmware enumerates as 1519:0443 or 8087:0940 (cdc_acm + cdc_ncm).
    for (int i = 0; ok && i < 600 && !mainFirmwarePresent(); i++) usleep(100000);
    ok = ok && mainFirmwarePresent();
    LOG(ok ? INFO : ERROR) << "XMM7160 boot " << (ok ? "done" : "failed");
    return ok;
}

}  // namespace android::hardware::radio::samsung::modem
