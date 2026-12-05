/*
 * SPDX-FileCopyrightText: 2026 The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#define LOG_TAG "samsung-ipc-radio"

#include "Modem.h"

#include <android-base/logging.h>
#include <android-base/file.h>
#include <android-base/properties.h>
#include <android-base/strings.h>

#include <dirent.h>
#include <unistd.h>

#include <cstring>
#include <memory>

#include <algorithm>

#include "modem/ModemBoot.h"
#include "modem/Rfs.h"

namespace android::hardware::radio::samsung {

using namespace ipc;

namespace {
constexpr char kRadioPartition[] = "/dev/block/by-name/RADIO";

// tty of interface 0 (first CDC-ACM port) of the main firmware.
std::string findLinkTty() {
    // baseband-xmm7160 IPC link (HSIC link PM) when the kernel provides it
    if (!access("/sys/bus/usb/drivers/xmm7160-ipc/1-2:1.0", F_OK))
        return "/dev/xmm_ipc";
    std::unique_ptr<DIR, int (*)(DIR*)> d(opendir("/sys/bus/usb/devices"), closedir);
    struct dirent* e;
    while (d && (e = readdir(d.get()))) {
        std::string dev = e->d_name, vid, pid;
        if (dev.find(':') != std::string::npos) continue;
        std::string base = "/sys/bus/usb/devices/" + dev;
        if (!::android::base::ReadFileToString(base + "/idVendor", &vid) ||
            !::android::base::ReadFileToString(base + "/idProduct", &pid) ||
            !modem::isMainFirmware(strtoul(vid.c_str(), nullptr, 16),
                                   strtoul(pid.c_str(), nullptr, 16)))
            continue;
        std::string ttyDir = base + "/" + dev + ":1.0/tty";
        std::unique_ptr<DIR, int (*)(DIR*)> t(opendir(ttyDir.c_str()), closedir);
        struct dirent* te;
        while (t && (te = readdir(t.get())))
            if (!strncmp(te->d_name, "ttyACM", 6)) return std::string("/dev/") + te->d_name;
    }
    return "";
}

// AIDL Call::STATE_* = IPC status - 1
int callState(uint8_t status) {
    return status >= 1 && status <= 6 ? status - 1 : 0;
}

bool plausibleEntry(const std::vector<uint8_t>& d, size_t off) {
    if (off + 8 > d.size()) return false;
    uint8_t typeHi = d[off + 1];
    uint8_t status = d[off + 4];
    return typeHi >= 1 && typeHi <= 8 && status >= 1 && status <= 6;
}

// Entry: u16 type, id, dir (1 = MO), status, mpty, numlen, prefix, number,
// optionally followed (firmware feature) by u8 namelen, name, u16, u8.
std::vector<CallEntry> parseCallList(const std::vector<uint8_t>& d) {
    std::vector<CallEntry> out;
    if (d.empty()) return out;
    size_t count = d[0], off = 1;
    for (size_t i = 0; i < count && off + 8 <= d.size(); i++) {
        CallEntry c;
        uint16_t type = d[off] | d[off + 1] << 8;
        c.id = d[off + 2];
        c.isMt = d[off + 3] != 1;
        c.state = callState(d[off + 4]);
        c.isMpty = d[off + 5] == 1;
        size_t numLen = d[off + 6];
        uint8_t prefix = d[off + 7];
        c.isVoice = (type & 0xff00) == 0x0100 || (type & 0xff00) == 0x0700 ||
                    (type >= 0x0500 && type < 0x0504);
        size_t numOff = off + 8;
        if (numOff + numLen > d.size()) break;
        c.number.assign(d.begin() + numOff, d.begin() + numOff + numLen);
        c.toa = (!c.number.empty() && c.number[0] == '+') || ((prefix & 0x7f) >> 4) == 1 ? 0x91
                                                                                           : 0x81;
        if (c.toa == 0x91 && !c.number.empty() && c.number[0] != '+') c.number = "+" + c.number;
        size_t next = numOff + numLen;
        // Pick the layout that makes the next entry (if any) plausible.
        if (i + 1 < count && !plausibleEntry(d, next) && next < d.size()) {
            size_t alt = next + 1 + d[next] + 3;
            if (plausibleEntry(d, alt)) next = alt;
        }
        out.push_back(c);
        off = next;
    }
    return out;
}

// act -> AIDL RadioTechnology
}  // namespace

Modem& Modem::get() {
    static Modem modem;
    return modem;
}

void Modem::addListener(Listener l) {
    std::lock_guard<std::mutex> lock(mListenerLock);
    mListeners.push_back(std::move(l));
}

void Modem::notify(Event e, const std::vector<uint8_t>& payload) {
    std::vector<Listener> ls;
    {
        std::lock_guard<std::mutex> lock(mListenerLock);
        ls = mListeners;
    }
    for (auto& l : ls) l(e, payload);
}

void Modem::start() {
    mThread = std::thread(&Modem::mainLoop, this);
    mAudioThread = std::thread(&Modem::audioLoop, this);
}

void Modem::mainLoop() {
    modem::ModemBoot boot(kRadioPartition, nvPath());
    for (int attempt = 0;; attempt++) {
        if (!modem::ModemBoot::mainFirmwarePresent() && !boot.boot()) {
            LOG(ERROR) << "Modem boot failed (attempt " << attempt << ")";
            boot.setPower(false);
            sleep(std::min(5 << std::min(attempt, 4), 60));
            continue;
        }
        std::string tty;
        for (int i = 0; i < 100 && (tty = findLinkTty()).empty(); i++) usleep(100000);
        if (tty.empty() || !mLink.open(tty)) {
            LOG(ERROR) << "No SIPC5 tty for the modem";
            boot.setPower(false);
            sleep(5);
            continue;
        }
        attempt = 0;
        modem::RfsServer::attach(&mLink, nvPath());
        mIpc.setUnsolHandler([this](const Message& m) { onUnsol(m); });
        mIpc.attach(&mLink);
        mAvailable = true;
        // PWR_UP arrives on its own; query anyway in case it was missed.
        initAfterPowerUp();

        // The link drops when the modem crashes or resets.
        while (modem::ModemBoot::mainFirmwarePresent() && !access(tty.c_str(), F_OK)) sleep(2);
        LOG(ERROR) << "Modem link lost: restarting";
        mAvailable = false;
        mRadioOn = false;
        mIpc.detach();
        mLink.close();
        {
            std::lock_guard<std::mutex> lock(mLock);
            calls.clear();
            voiceReg = dataReg = {};
            pinStatus = PIN_CARD_NOT_PRESENT;
        }
        notify(Event::ModemReset);
        boot.setPower(false);
        sleep(1);
    }
}

void Modem::initAfterPowerUp() {
    // Baseband version, IMEI, SIM, radio state.
    mIpc.send(MISC_ME_VERSION, GET, {0xff}, [this](const Reply& r) {
        if (!r.ok) return;
        std::string v(r.msg.data.begin() + std::min<size_t>(1, r.msg.data.size()),
                      r.msg.data.begin() + std::min<size_t>(33, r.msg.data.size()));
        std::lock_guard<std::mutex> lock(mLock);
        baseband = ::android::base::Trim(std::string(v.c_str()));
    });
    mIpc.send(MISC_ME_SN, GET, {0x01 /* IMEI */}, [this](const Reply& r) {
        if (!r.ok || r.msg.data.size() < 2) return;
        size_t len = std::min<size_t>(r.msg.u8(1), r.msg.data.size() - 2);
        std::lock_guard<std::mutex> lock(mLock);
        imei.assign(r.msg.data.begin() + 2, r.msg.data.begin() + 2 + len);
        imei = imei.substr(0, 15);
    });
    querySim();
    mIpc.send(PWR_PHONE_STATE, EXEC,
              std::vector<uint8_t>(std::begin(PHONE_STATE_LPM), std::end(PHONE_STATE_LPM)));
    notify(Event::RadioState);
}

// SEC_SIMAPPS_INFO RESP: {napps, per app 24 bytes: type (0 USIM), aidlen, aid[16], state, ...}
void Modem::querySimApps() {
    mIpc.send(SEC_SIMAPPS_INFO, GET, {}, [this](const Reply& r) {
        if (!r.ok || r.msg.data.empty()) return;
        const auto& d = r.msg.data;
        size_t n = d[0];
        std::vector<uint8_t> aid;
        for (size_t i = 0; i < n && 1 + 24 * (i + 1) <= d.size(); i++) {
            const uint8_t* a = d.data() + 1 + 24 * i;
            if (a[0] == 0 && a[1] > 0 && a[1] <= 16) {
                aid.assign(a + 2, a + 2 + a[1]);
                break;
            }
        }
        if (aid.empty()) return;
        bool changed;
        {
            std::lock_guard<std::mutex> lock(mLock);
            changed = usimAid != aid;
            usimAid = aid;
        }
        LOG(INFO) << "USIM AID " << aid.size() << " bytes";
        if (changed) {
            readIccid();
            notify(Event::SimStatus);
        }
    });
}

// EF_ICCID (2FE2 under 3F00) via RSIM READ BINARY, BCD nibble-swapped.
void Modem::readIccid() {
    std::vector<uint8_t> d(37, 0);
    d[0] = RSIM_READ_BINARY;
    {
        std::lock_guard<std::mutex> lock(mLock);
        d[2] = (uint8_t)std::min<size_t>(usimAid.size(), 16);
        std::copy(usimAid.begin(), usimAid.begin() + d[2], d.begin() + 3);
    }
    d[19] = 0xe2; d[20] = 0x2f;    // fid 2FE2
    d[21] = 1; d[22] = 0x00; d[23] = 0x3f;  // path 3F00
    d[36] = 10;
    mIpc.send(SEC_RSIM_ACCESS, GET, d, [this](const Reply& r) {
        if (!r.ok || r.msg.data.size() < 3 || r.msg.data[0] != 0x90) return;
        std::string s;
        size_t len = std::min<size_t>(r.msg.data[2], r.msg.data.size() - 3);
        for (size_t i = 0; i < len; i++) {
            uint8_t b = r.msg.data[3 + i];
            for (uint8_t nib : {(uint8_t)(b & 0xf), (uint8_t)(b >> 4)})
                if (nib < 10) s += (char)('0' + nib);
                else if (nib != 0xf) s += (char)('a' + nib - 10);
        }
        LOG(INFO) << "ICCID read (" << s.size() << " digits)";
        {
            std::lock_guard<std::mutex> lock(mLock);
            iccid = s;
        }
        notify(Event::SimStatus);
    });
}

void Modem::stkServiceRunning() {
    std::vector<std::vector<uint8_t>> pending;
    {
        std::lock_guard<std::mutex> lock(mLock);
        stkRunning = true;
        pending.swap(stkPending);
    }
    for (auto& c : pending) notify(Event::StkCommand, c);
}

void Modem::querySim() {
    querySimApps();
    mIpc.send(SEC_PIN_STATUS, GET, {}, [this](const Reply& r) {
        if (!r.ok) return;
        {
            std::lock_guard<std::mutex> lock(mLock);
            pinStatus = r.msg.u8(0, PIN_CARD_NOT_PRESENT);
            pinLock = r.msg.u8(1);
            LOG(INFO) << "PIN status resp " << (int)pinStatus << " " << (int)pinLock;
        }
        notify(Event::SimStatus);
    });
    mIpc.send(SEC_SIM_ICC_TYPE, GET, {}, [this](const Reply& r) {
        if (!r.ok) return;
        std::lock_guard<std::mutex> lock(mLock);
        simCardType = r.msg.u8(0);
    });
}

bool Modem::setRadioPower(bool on) {
    if (!mAvailable) return false;
    const uint8_t* s = on ? PHONE_STATE_NORMAL : PHONE_STATE_LPM;
    Reply r = mIpc.request(PWR_PHONE_STATE, EXEC, {s[0], s[1]});
    // The modem confirms with GEN_PHONE_RES and then notifies PWR_PHONE_STATE.
    mRadioOn = on;
    notify(Event::RadioState);
    if (on) {
        mIpc.send(SMS_DEVICE_READY, SET, {});
        refreshRegistration();
    }
    return r.ok || r.phoneRes == 0;
}

void Modem::refreshCalls(std::function<void()> done) {
    mIpc.send(CALL_LIST, GET, {}, [this, done](const Reply& r) {
        if (r.ok) {
            auto list = parseCallList(r.msg.data);
            std::lock_guard<std::mutex> lock(mLock);
            calls = std::move(list);
        }
        updateCallAudio();
        if (done) done();
    });
}

void Modem::refreshRegistration() {
    for (uint8_t domain : {DOMAIN_CS, DOMAIN_PS})
        mIpc.send(NET_REGIST, GET, {0xff, domain}, [this](const Reply& r) {
            if (r.ok) onUnsol(r.msg);
        });
    mIpc.send(NET_SERVING_NETWORK, GET, {}, [this](const Reply& r) {
        if (r.ok) onUnsol(r.msg);
    });
    mIpc.send(DISP_RSSI_INFO, GET, {}, [this](const Reply& r) {
        if (r.ok) onUnsol(r.msg);
    });
}

void Modem::onUnsol(const Message& m) {
    const auto& d = m.data;
    switch (m.command) {
        case PWR_PHONE_PWR_UP:
            LOG(INFO) << "Modem powered up";
            initAfterPowerUp();
            break;
        case PWR_PHONE_STATE:
            mRadioOn = m.u8(0) >= 2 && m.u8(0) <= 4;
            notify(Event::RadioState);
            if (mRadioOn) refreshRegistration();
            break;
        case SEC_PIN_STATUS: {
            {
                std::lock_guard<std::mutex> lock(mLock);
                pinStatus = m.u8(0, PIN_CARD_NOT_PRESENT);
                pinLock = m.u8(1);
                LOG(INFO) << "PIN status " << (int)m.type << ": " << (int)pinStatus << " " << (int)pinLock;
            }
            querySimApps();
            if (pinStatus == PIN_INIT_COMPLETE || pinStatus == PIN_PB_INIT_COMPLETE) {
                mIpc.send(MISC_ME_IMSI, GET, {}, [this](const Reply& r) {
                    if (!r.ok || r.msg.data.empty()) return;
                    size_t len = std::min<size_t>(r.msg.u8(0), r.msg.data.size() - 1);
                    std::lock_guard<std::mutex> lock(mLock);
                    imsi.assign(r.msg.data.begin() + 1, r.msg.data.begin() + 1 + len);
                });
                mIpc.send(SEC_SIM_ICC_TYPE, GET, {}, [this](const Reply& r) {
                    if (!r.ok) return;
                    std::lock_guard<std::mutex> lock(mLock);
                    simCardType = r.msg.u8(0);
                });
            }
            notify(Event::SimStatus);
            break;
        }
        case NET_REGIST: {
            if (d.size() < 3) break;
            RegInfo r{.status = d[2], .act = d[0], .lac = m.u16(4), .cid = m.u32(6),
                      .rejectCause = m.u8(10)};
            {
                std::string hx;
                char b[4];
                for (uint8_t c : d) { snprintf(b, sizeof(b), "%02x ", c); hx += b; }
                LOG(INFO) << "NET_REGIST " << hx;
            }
            {
                std::lock_guard<std::mutex> lock(mLock);
                (d[1] == DOMAIN_PS ? dataReg : voiceReg) = r;
            }
            notify(Event::NetworkState);
            break;
        }
        case NET_SERVING_NETWORK: {
            if (d.size() < 9) break;
            std::string p(d.begin() + 3, d.begin() + 9);
            auto hash = p.find('#');
            if (hash != std::string::npos) p.resize(hash);
            {
                std::lock_guard<std::mutex> lock(mLock);
                plmn = p.find_first_not_of("0123456789") == std::string::npos ? p : "";
            }
            notify(Event::NetworkState);
            break;
        }
        case DISP_RSSI_INFO: {
            uint8_t raw = m.u8(0, 0xff);
            Signal s;
            s.gsmAsu = raw == 0xff ? 99 : raw < 0x34 ? 31 : raw < 0x71 ? (0x71 - raw) / 2 : 0;
            if (m.u8(4)) s.lteRsrp = m.u8(4);
            if (m.u8(5)) s.lteRsrq = m.u8(5);
            if (d.size() >= 8 && m.u16(6) < 0x1f5) s.lteRssnr = (int)m.u16(6) - 200;
            {
                std::lock_guard<std::mutex> lock(mLock);
                signal = s;
            }
            notify(Event::Signal);
            break;
        }
        case DISP_ICON_INFO:
            break;
        case SND_WB_AMR_REPORT:
            mWideband = m.u8(0) != 0;
            break;
        case CALL_INCOMING:
            notify(Event::Ring);
            [[fallthrough]];
        case CALL_STATUS:
            if (m.command == CALL_STATUS && d.size() >= 6) {
                // {u16 type, id, status, u16 end cause}
                uint8_t status = d[3];
                if (status == 3 /* released */) lastCallFailCause = m.u16(4) & 0xff ?: 16;
            }
            refreshCalls([this] { notify(Event::CallState); });
            break;
        case CALL_WAITING:
            refreshCalls([this] { notify(Event::CallState); });
            break;
        case SMS_INCOMING_MSG: {
            // {msg_type, type, u16 sim_index, id, length, pdu}
            if (d.size() < 6) break;
            size_t len = std::min<size_t>(d[5], d.size() - 6);
            std::vector<uint8_t> pdu(d.begin() + 6, d.begin() + 6 + len);
            pdu.insert(pdu.begin(), d[4]);  // keep the message id in front
            notify(Event::NewSms, pdu);
            break;
        }
        case SAT_PROACTIVE_CMD: {
            // INDI {u16 len, BER-TLV D0..}
            if (m.type == RESP || d.size() < 3) break;
            size_t len = std::min<size_t>(m.u16(0), d.size() - 2);
            std::vector<uint8_t> cmd(d.begin() + 2, d.begin() + 2 + len);
            // SET UP EVENT LIST: stock also hands the event list (tag 19/99) to the CP
            if (cmd.size() > 6 && cmd[2] == 0x81 && cmd[5] == 0x05) {
                for (size_t i = 2; i + 2 <= cmd.size();) {
                    uint8_t tag = cmd[i] & 0x7f, l = cmd[i + 1];
                    if (i + 2 + l > cmd.size()) break;
                    if (tag == 0x19) {
                        std::vector<uint8_t> ev(18, 0);
                        ev[0] = l;
                        for (size_t k = 0; k < l && k < 17; k++) ev[1 + k] = cmd[i + 2 + k];
                        mIpc.send(SAT_SETUP_EVENT_LIST, GET, ev);
                    }
                    i += 2 + l;
                }
            }
            LOG(INFO) << "STK proactive cmd type " << (cmd.size() > 5 ? (int)cmd[5] : -1);
            bool running;
            {
                std::lock_guard<std::mutex> lock(mLock);
                running = stkRunning;
                if (!running) stkPending.push_back(cmd);
            }
            if (running) notify(Event::StkCommand, cmd);
            break;
        }
        case SAT_ENVELOPE_CMD:
            break;  // envelope status NOTI {sw1 sw2 00}
        default:
            {
                std::string hx;
                char b[4];
                for (size_t i = 0; i < d.size() && i < 48; i++) {
                    snprintf(b, sizeof(b), "%02x ", d[i]);
                    hx += b;
                }
                LOG(INFO) << "unhandled IPC " << std::hex << m.command << " type " << (int)m.type
                          << ": " << hx;
            }
            break;
    }
}

/* ------------------------------- call audio ------------------------------ */

// The audio HAL publishes the call route; the modem needs its matching audio
// path (echo/gain profile) and the PCM clock while a call is up.
void Modem::audioLoop() {
    mVoice.load("/vendor/etc/voice_paths.conf");
    std::string route, volume;
    bool active = false;
    for (;; usleep(200000)) {
        std::string r = ::android::base::GetProperty("vendor.audio.call.route", "none");
        std::string v = ::android::base::GetProperty("vendor.audio.call.volume", "4");
        bool a = mClockOn;
        if (r == route && v == volume && a == active) continue;
        // Codec side first, so the PCM clocks run when the modem starts.
        mVoice.update(a, r, mWideband);
        bool changed = r != route || v != volume || (a && !active);
        route = r;
        volume = v;
        active = a;
        if (!mAvailable || !changed || !a) continue;
        uint8_t path = PATH_HANDSET, type = VOLUME_VOICE;
        if (r == "speaker") path = PATH_SPEAKER, type = VOLUME_SPEAKER;
        else if (r == "headset") path = PATH_HEADSET, type = VOLUME_HEADSET;
        else if (r == "headphone") path = PATH_HEADPHONE, type = VOLUME_HEADSET;
        else if (r == "bluetooth") path = PATH_BLUETOOTH, type = VOLUME_BTVOICE;
        mIpc.send(SND_AUDIO_PATH_CTRL, SET, {path, 0});
        mIpc.send(SND_SPKR_VOLUME_CTRL, SET,
                  {type, (uint8_t)std::clamp(atoi(v.c_str()), 0, 5)});
    }
}

void Modem::updateCallAudio() {
    bool active;
    {
        std::lock_guard<std::mutex> lock(mLock);
        active = !calls.empty();
    }
    if (active == mClockOn) return;
    mClockOn = active;
    mIpc.send(SND_CLOCK_CTRL, EXEC, {(uint8_t)(active ? 1 : 0)});
    ::android::base::SetProperty("vendor.radio.call_active", active ? "1" : "0");
}

}  // namespace android::hardware::radio::samsung
