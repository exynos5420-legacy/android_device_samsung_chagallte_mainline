/*
 * SPDX-FileCopyrightText: 2026 The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#define LOG_TAG "xmm7160-usb"

#include "UsbBulk.h"

#include <android-base/file.h>
#include <android-base/logging.h>
#include <android-base/strings.h>

#include <dirent.h>
#include <fcntl.h>
#include <linux/usb/ch9.h>
#include <linux/usbdevice_fs.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <chrono>
#include <cstring>
#include <thread>

namespace android::hardware::radio::samsung::modem {

namespace {
std::string sysfsAttr(const std::string& dev, const char* name) {
    std::string v;
    ::android::base::ReadFileToString("/sys/bus/usb/devices/" + dev + "/" + name, &v);
    return ::android::base::Trim(v);
}
}  // namespace

bool UsbBulk::open(const std::vector<std::pair<uint16_t, uint16_t>>& ids, int timeoutMs) {
    close();
    auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    while (std::chrono::steady_clock::now() < deadline) {
        DIR* d = opendir("/sys/bus/usb/devices");
        struct dirent* e;
        while (d && (e = readdir(d))) {
            std::string dev = e->d_name;
            if (dev.find(':') != std::string::npos || dev[0] == '.') continue;
            uint16_t vid = strtoul(sysfsAttr(dev, "idVendor").c_str(), nullptr, 16);
            uint16_t pid = strtoul(sysfsAttr(dev, "idProduct").c_str(), nullptr, 16);
            for (auto& [v, p] : ids) {
                if (vid != v || pid != p) continue;
                int bus = atoi(sysfsAttr(dev, "busnum").c_str());
                int num = atoi(sysfsAttr(dev, "devnum").c_str());
                char path[64];
                snprintf(path, sizeof(path), "/dev/bus/usb/%03d/%03d", bus, num);
                mFd = ::open(path, O_RDWR | O_CLOEXEC);
                if (mFd < 0) {
                    PLOG(ERROR) << "open " << path;
                    continue;
                }
                mPid = pid;
                if (claim()) {
                    closedir(d);
                    LOG(INFO) << "Modem USB " << std::hex << vid << ":" << pid << " at " << path;
                    return true;
                }
                close();
            }
        }
        if (d) closedir(d);
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    return false;
}

// Parse the active configuration (usbfs read() returns the raw descriptors)
// and claim the first interface with a bulk IN and OUT endpoint.
bool UsbBulk::claim() {
    std::vector<uint8_t> desc(4096);
    ssize_t n = ::read(mFd, desc.data(), desc.size());
    if (n <= 0) return false;
    desc.resize(n);
    int iface = -1;
    uint8_t in = 0, out = 0;
    for (size_t i = 0; i + 2 <= desc.size() && desc[i] >= 2; i += desc[i]) {
        uint8_t type = desc[i + 1];
        if (type == USB_DT_INTERFACE) {
            if (iface >= 0 && in && out) break;
            iface = desc[i + 2];
            in = out = 0;
        } else if (type == USB_DT_ENDPOINT && iface >= 0 && i + 4 < desc.size()) {
            uint8_t addr = desc[i + 2], attr = desc[i + 3];
            if ((attr & USB_ENDPOINT_XFERTYPE_MASK) != USB_ENDPOINT_XFER_BULK) continue;
            if (addr & USB_DIR_IN) in = addr;
            else out = addr;
        }
    }
    if (iface < 0 || !in || !out) {
        LOG(ERROR) << "No bulk interface on the modem USB device";
        return false;
    }
    struct usbdevfs_ioctl drv = {.ifno = iface, .ioctl_code = USBDEVFS_DISCONNECT, .data = nullptr};
    ioctl(mFd, USBDEVFS_IOCTL, &drv);  // detach a kernel driver if one bound
    unsigned int ifno = iface;
    if (ioctl(mFd, USBDEVFS_CLAIMINTERFACE, &ifno)) {
        PLOG(ERROR) << "claim interface " << iface;
        return false;
    }
    mIface = iface;
    mEpIn = in;
    mEpOut = out;
    return true;
}

void UsbBulk::close() {
    if (mFd < 0) return;
    if (mIface >= 0) {
        unsigned int ifno = mIface;
        ioctl(mFd, USBDEVFS_RELEASEINTERFACE, &ifno);
    }
    ::close(mFd);
    mFd = -1;
    mIface = -1;
    mPending.clear();
}

bool UsbBulk::write(const void* data, size_t len, int timeoutMs) {
    auto* p = static_cast<const uint8_t*>(data);
    // Like the stock link driver (one URB with URB_ZERO_PACKET per write):
    // a write that is a multiple of the 512-byte max packet ends with a
    // zero-length packet, else the boot ROM keeps waiting for the PSI.
    bool zlp = len && len % 512 == 0;
    while (len) {
        size_t chunk = std::min<size_t>(len, 16384);
        struct usbdevfs_bulktransfer bt = {.ep = mEpOut, .len = (unsigned)chunk,
                                           .timeout = (unsigned)timeoutMs, .data = (void*)p};
        int n = ioctl(mFd, USBDEVFS_BULK, &bt);
        if (n < 0) {
            PLOG(ERROR) << "bulk out";
            return false;
        }
        p += n;
        len -= n;
    }
    if (zlp) {
        struct usbdevfs_bulktransfer bt = {.ep = mEpOut, .len = 0,
                                           .timeout = (unsigned)timeoutMs, .data = nullptr};
        if (ioctl(mFd, USBDEVFS_BULK, &bt) < 0) {
            PLOG(ERROR) << "bulk out ZLP";
            return false;
        }
    }
    return true;
}

bool UsbBulk::reset() {
    if (ioctl(mFd, USBDEVFS_RESET, 0) < 0) {
        PLOG(WARNING) << "USBDEVFS_RESET";
        return false;
    }
    return true;
}

size_t UsbBulk::poll(int timeoutMs) {
    uint8_t buf[16384];
    struct usbdevfs_bulktransfer bt = {.ep = mEpIn, .len = sizeof(buf), .timeout = (unsigned)timeoutMs,
                                       .data = buf};
    int n = ioctl(mFd, USBDEVFS_BULK, &bt);
    if (n > 0) mPending.insert(mPending.end(), buf, buf + n);
    return mPending.size();
}

bool UsbBulk::read(void* data, size_t len, int timeoutMs) {
    auto* p = static_cast<uint8_t*>(data);
    auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    while (mPending.size() < len) {
        if (std::chrono::steady_clock::now() > deadline) {
            LOG(ERROR) << "bulk in timeout";
            return false;
        }
        uint8_t buf[16384];
        struct usbdevfs_bulktransfer bt = {.ep = mEpIn, .len = sizeof(buf), .timeout = 1000,
                                           .data = buf};
        int n = ioctl(mFd, USBDEVFS_BULK, &bt);
        if (n < 0) {
            if (errno == ETIMEDOUT) continue;
            PLOG(ERROR) << "bulk in";
            return false;
        }
        mPending.insert(mPending.end(), buf, buf + n);
    }
    memcpy(p, mPending.data(), len);
    mPending.erase(mPending.begin(), mPending.begin() + len);
    return true;
}

}  // namespace android::hardware::radio::samsung::modem
