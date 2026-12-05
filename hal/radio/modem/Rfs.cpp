/*
 * SPDX-FileCopyrightText: 2026 The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#define LOG_TAG "samsung-rfs"

#include "Rfs.h"

#include <android-base/logging.h>
#include <android-base/unique_fd.h>

#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include <cstring>
#include <mutex>
#include <set>
#include <vector>

namespace android::hardware::radio::samsung::modem {

namespace {

/*
 * SIPC5 RFS frame payload (stock umts_rfs0, the kernel strips the legacy u32
 * length the stock RIL sees): cmd, id, then the command body. Replies of the
 * stock Nv class: cmd, id, i32 result, i32 errno [, data].
 */
enum : uint8_t {
    NV_READ_ITEM = 0x01,
    NV_WRITE_ITEM = 0x02,
    READ_FILE = 0x03,
    WRITE_FILE = 0x04,
    LSEEK_FILE = 0x05,
    CLOSE_FILE = 0x06,
    OPEN_FILE = 0x11,
    GET_FILE_INFO_BY_HANDLE = 0x13,
};

// CP file operations live here (stock: RIL rfs directory on /data)
constexpr char kRfsRoot[] = "/data/vendor/radio/rfs";
constexpr size_t kMaxIo = 0x40000;

std::mutex gLock;
std::set<int> gHandles;  // fds opened for the CP, never touch anything else

uint32_t get32(const uint8_t* d, size_t len, size_t off) {
    uint32_t v = 0;
    if (off + 4 <= len) memcpy(&v, d + off, 4);
    return v;
}

void put32(std::vector<uint8_t>& v, uint32_t x) {
    for (int i = 0; i < 4; i++) v.push_back(x >> (8 * i));
}

void put16(std::vector<uint8_t>& v, uint16_t x) {
    v.push_back(x);
    v.push_back(x >> 8);
}

void send(ipc::SipcLink* link, uint8_t cmd, uint8_t id, const std::vector<uint8_t>& body) {
    std::vector<uint8_t> frame{cmd, id};
    frame.insert(frame.end(), body.begin(), body.end());
    link->write(ipc::CH_RFS_0, frame.data(), frame.size());
}

void sendResult(ipc::SipcLink* link, uint8_t cmd, uint8_t id, int32_t ret, int32_t err) {
    std::vector<uint8_t> b;
    put32(b, ret);
    put32(b, err);
    send(link, cmd, id, b);
}

bool validHandle(int fd) {
    std::lock_guard<std::mutex> l(gLock);
    return gHandles.count(fd);
}

// CP path -> sandbox path; refuses absolute escapes and ".."
bool mapPath(const uint8_t* p, size_t n, std::string* out) {
    std::string s(reinterpret_cast<const char*>(p), strnlen(reinterpret_cast<const char*>(p), n));
    while (!s.empty() && s[0] == '/') s.erase(0, 1);
    if (s.empty() || s.find("..") != std::string::npos) return false;
    *out = std::string(kRfsRoot) + "/" + s;
    return true;
}

void mkdirs(const std::string& file) {
    for (size_t i = strlen(kRfsRoot); (i = file.find('/', i + 1)) != std::string::npos;)
        mkdir(file.substr(0, i).c_str(), 0770);
}

void putTime(std::vector<uint8_t>& v, time_t t) {
    struct tm tm;
    gmtime_r(&t, &tm);
    v.push_back(tm.tm_year - 100);
    v.push_back(tm.tm_mon + 1);
    v.push_back(tm.tm_mday);
    v.push_back(tm.tm_hour);
    v.push_back(tm.tm_min);
    v.push_back(tm.tm_sec);
}

void handle(ipc::SipcLink* link, const std::string& nvPath, const uint8_t* pkt, size_t n) {
    uint8_t cmd = pkt[0], id = pkt[1];
    const uint8_t* d = pkt + 2;
    size_t len = n - 2;
    std::vector<uint8_t> out;
    switch (cmd) {
        case NV_READ_ITEM: {
            uint32_t offset = get32(d, len, 0), size = get32(d, len, 4);
            std::vector<uint8_t> buf(size <= 0x100000 ? size : 0);
            ::android::base::unique_fd nv(open(nvPath.c_str(), O_RDONLY | O_CLOEXEC));
            bool ok = nv >= 0 && size <= 0x100000 &&
                      pread(nv, buf.data(), size, offset) == (ssize_t)size;
            out.push_back(ok ? 1 : 0);
            put32(out, offset);
            put32(out, ok ? size : 0);
            if (ok) out.insert(out.end(), buf.begin(), buf.end());
            LOG(INFO) << "NV read 0x" << std::hex << offset << "+" << size << (ok ? "" : " failed");
            send(link, cmd, id, out);
            return;
        }
        case NV_WRITE_ITEM: {
            uint32_t offset = get32(d, len, 0), size = get32(d, len, 4);
            ::android::base::unique_fd nv(open(nvPath.c_str(), O_WRONLY | O_CLOEXEC));
            bool ok = nv >= 0 && len >= 8 + size &&
                      pwrite(nv, d + 8, size, offset) == (ssize_t)size && fsync(nv) == 0;
            out.push_back(ok ? 1 : 0);
            put32(out, offset);
            put32(out, ok ? size : 0);
            LOG(INFO) << "NV write 0x" << std::hex << offset << "+" << size << (ok ? "" : " failed");
            send(link, cmd, id, out);
            return;
        }
        case OPEN_FILE: {
            uint32_t flags = get32(d, len, 0), plen = get32(d, len, 4);
            std::string path;
            int fd = -1, err = EINVAL;
            if (len >= 8 && mapPath(d + 8, std::min<size_t>(plen, len - 8), &path)) {
                int f = flags & (O_ACCMODE | O_CREAT | O_TRUNC | O_APPEND | O_EXCL);
                if (f & O_CREAT) mkdirs(path);
                fd = open(path.c_str(), f | O_CLOEXEC, 0660);
                err = fd < 0 ? errno : 0;
                if (fd >= 0) {
                    std::lock_guard<std::mutex> l(gLock);
                    gHandles.insert(fd);
                }
            }
            LOG(INFO) << "RFS open " << path << " flags 0x" << std::hex << flags << " -> " << std::dec
                      << fd << " (" << strerror(err) << ")";
            sendResult(link, cmd, id, fd, err);
            return;
        }
        case READ_FILE: {
            int fd = get32(d, len, 0);
            uint32_t size = std::min<uint32_t>(get32(d, len, 4), kMaxIo);
            std::vector<uint8_t> buf(size);
            ssize_t r = validHandle(fd) ? read(fd, buf.data(), size) : (errno = EBADF, -1);
            int err = r < 0 ? errno : 0;
            put32(out, r > 0 ? r : 0);
            put32(out, err);
            if (r > 0) out.insert(out.end(), buf.begin(), buf.begin() + r);
            send(link, cmd, id, out);
            return;
        }
        case WRITE_FILE: {
            int fd = get32(d, len, 0);
            uint32_t size = get32(d, len, 4);
            ssize_t r = (validHandle(fd) && len >= 8 + (size_t)size) ? write(fd, d + 8, size)
                                                                      : (errno = EBADF, -1);
            sendResult(link, cmd, id, r, r < 0 ? errno : 0);
            return;
        }
        case LSEEK_FILE: {
            int fd = get32(d, len, 0);
            off_t r = validHandle(fd) ? lseek(fd, (int32_t)get32(d, len, 4), get32(d, len, 8))
                                      : (errno = EBADF, -1);
            put32(out, 0);
            put32(out, r);
            put32(out, r < 0 ? errno : 0);
            send(link, cmd, id, out);
            return;
        }
        case CLOSE_FILE: {
            int fd = get32(d, len, 0);
            int r = -1, err = EBADF;
            {
                std::lock_guard<std::mutex> l(gLock);
                if (gHandles.erase(fd)) {
                    r = close(fd);
                    err = r < 0 ? errno : 0;
                }
            }
            sendResult(link, cmd, id, r, err);
            return;
        }
        case GET_FILE_INFO_BY_HANDLE: {
            int fd = get32(d, len, 0);
            struct stat st;
            bool ok = validHandle(fd) && fstat(fd, &st) == 0;
            int err = ok ? 0 : (validHandle(fd) ? errno : EBADF);
            put16(out, ok ? 0 : 0xffff);
            put16(out, ok ? 0 : 0xffff);
            put16(out, ok ? (S_ISDIR(st.st_mode) ? 1 : 2) : 0);
            put32(out, ok ? st.st_size : 0);
            putTime(out, ok ? st.st_ctime : 0);
            putTime(out, ok ? st.st_mtime : 0);
            put32(out, err);
            send(link, cmd, id, out);
            return;
        }
        default:
            LOG(WARNING) << "RFS command 0x" << std::hex << (int)cmd << " not supported";
            sendResult(link, cmd, id, -1, ENOSYS);
            return;
    }
}

}  // namespace

void RfsServer::attach(ipc::SipcLink* link, const std::string& nvPath) {
    mkdir("/data/vendor/radio", 0770);
    mkdir(kRfsRoot, 0770);
    link->setHandler(ipc::CH_RFS_0, [link, nvPath](const uint8_t* d, size_t n) {
        if (n < 2) return;
        handle(link, nvPath, d, n);
    });
}

}  // namespace android::hardware::radio::samsung::modem
