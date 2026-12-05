/*
 * SPDX-FileCopyrightText: 2026 The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 *
 * Minimal usbfs bulk access to the modem's boot ROM / PSI / EBL USB device.
 */

#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace android::hardware::radio::samsung::modem {

class UsbBulk {
  public:
    ~UsbBulk() { close(); }
    // Waits for one of the given VID:PID pairs and claims its bulk interface.
    bool open(const std::vector<std::pair<uint16_t, uint16_t>>& ids, int timeoutMs);
    void close();
    bool write(const void* data, size_t len, int timeoutMs = 5000);
    // Reads exactly len bytes (bulk packets are buffered).
    bool read(void* data, size_t len, int timeoutMs = 5000);
    // One short bulk-in transfer into the pending buffer; returns bytes pending.
    size_t poll(int timeoutMs);
    // USB port reset of the open device (re-enumeration with new descriptors)
    bool reset();
    const std::vector<uint8_t>& pending() const { return mPending; }
    uint16_t pid() const { return mPid; }

  private:
    bool claim();
    int mFd = -1;
    int mIface = -1;
    uint8_t mEpIn = 0, mEpOut = 0;
    uint16_t mPid = 0;
    std::vector<uint8_t> mPending;
};

}  // namespace android::hardware::radio::samsung::modem
