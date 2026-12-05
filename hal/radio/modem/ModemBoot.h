/*
 * SPDX-FileCopyrightText: 2026 The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 *
 * Intel XMM7160 flashless boot over HSIC (SM-T805), protocol as the stock cbd
 * ("cbd -txmm7160 -bh -mh -p 13"): PSI and EBL to the boot ROM, then the
 * firmware images of the RADIO partition and the NV data from /efs.
 *
 * Power and HSIC sequencing are done by the kernel modem driver (WWAN
 * rfkill); the boot ROM, PSI and EBL are reached through usbfs and the main
 * firmware binds to the upstream cdc_acm / cdc_ncm drivers.
 */

#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "UsbBulk.h"

namespace android::hardware::radio::samsung::modem {

// Main firmware USB IDs (2x CDC-ACM + 4x CDC-NCM); the first ACM port is the
// SIPC5 link.
constexpr uint16_t kVidIntel = 0x8087;
constexpr uint16_t kPidMain = 0x0940;
// XMM7160 main firmware: 8087:0940 (2 ACM + 4 NCM) or 1519:0443 (Comneon, 3 ACM + 4 NCM)
inline bool isMainFirmware(unsigned long vid, unsigned long pid) {
    return (vid == 0x8087 && pid == 0x0940) || (vid == 0x1519 && pid == 0x0443);
}

struct TocEntry {
    std::string name;
    uint32_t offset;
    uint32_t address;
    uint32_t size;
};

class ModemBoot {
  public:
    ModemBoot(std::string radio, std::string nvPath);
    bool boot();
    bool setPower(bool on);
    static bool mainFirmwarePresent();

  private:
    bool readToc();
    const TocEntry* entry(const char* name) const;
    bool readImage(const TocEntry& e, std::vector<uint8_t>* out, uint32_t size = 0);
    bool loadNv(std::vector<uint8_t>* out);

    bool writeAll(const void* data, size_t len);
    bool readAll(void* data, size_t len, int timeoutMs = 5000);
    bool readAck(uint16_t expected, int timeoutMs = 5000);
    bool openBootDevice(int timeoutMs);

    bool sendPsi();
    bool sendEbl();
    bool command(uint16_t cmd, const void* data, size_t len, bool readReply = true);
    bool flash(uint32_t address, const std::vector<uint8_t>& image);
    bool secure(const TocEntry* secpack, const TocEntry* image, const std::vector<uint8_t>* data);

    std::string mRadio, mNvPath;
    std::vector<TocEntry> mToc;
    UsbBulk mUsb;
    uint8_t mChipId = 0;
    uint16_t mPsiAck = 0;  // 0xdd01 (stock cbd) or 0xaa00 (XMM626-style PSI)
};

}  // namespace android::hardware::radio::samsung::modem
