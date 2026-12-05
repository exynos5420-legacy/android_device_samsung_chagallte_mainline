/*
 * SPDX-FileCopyrightText: 2026 The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#define LOG_TAG "samsung-ipc-radio"

#include "RadioServices.h"

#include <android-base/logging.h>
#include <android-base/strings.h>

namespace android::hardware::radio::samsung {

using namespace ipc;
using ndk::ScopedAStatus;
using aidlr::RadioError;
using aidlr::RadioIndicationType;
using aidlr::RadioResponseInfo;
using aidlr::RadioResponseType;
using aidlr::RadioTechnology;

namespace {

Modem& M() {
    return Modem::get();
}

RadioResponseInfo ok(int32_t serial) {
    return {RadioResponseType::SOLICITED, serial, RadioError::NONE};
}
RadioResponseInfo err(int32_t serial, RadioError e) {
    return {RadioResponseType::SOLICITED, serial, e};
}
RadioResponseInfo fromReply(int32_t serial, const Reply& r) {
    return r.ok ? ok(serial) : err(serial, r.phoneRes ? RadioError::GENERIC_FAILURE
                                                      : RadioError::RADIO_NOT_AVAILABLE);
}
constexpr auto UNSOL = RadioIndicationType::UNSOLICITED;

#define NEED_MODEM(method, ...)                                                       \
    if (!M().isAvailable()) {                                                         \
        if (mResp) mResp->method(err(serial, RadioError::RADIO_NOT_AVAILABLE) __VA_OPT__(, ) __VA_ARGS__); \
        return ScopedAStatus::ok();                                                   \
    }

std::string hexString(const uint8_t* d, size_t n) {
    static const char* h = "0123456789ABCDEF";
    std::string s;
    for (size_t i = 0; i < n; i++) {
        s += h[d[i] >> 4];
        s += h[d[i] & 15];
    }
    return s;
}

std::vector<uint8_t> fromHex(const std::string& s) {
    std::vector<uint8_t> out;
    for (size_t i = 0; i + 1 < s.size(); i += 2)
        out.push_back(strtoul(s.substr(i, 2).c_str(), nullptr, 16));
    return out;
}

RadioTechnology toRat(uint8_t act) {
    switch (act) {
        case ACT_GSM: return RadioTechnology::GSM;
        case ACT_GPRS: return RadioTechnology::GPRS;
        case ACT_EDGE: return RadioTechnology::EDGE;
        case ACT_UMTS:
        case ACT_UMTS2: return RadioTechnology::UMTS;
        case ACT_HSDPA: return RadioTechnology::HSDPA;
        case ACT_HSUPA: return RadioTechnology::HSUPA;
        case ACT_HSPA:
        case ACT_HSPA2:
        case ACT_HSPA3: return RadioTechnology::HSPA;
        case ACT_HSPAP:
        case ACT_HSPAP2:
        case ACT_HSPAP3: return RadioTechnology::HSPAP;
        case ACT_LTE:
        case ACT_LTE_CA: return RadioTechnology::LTE;
        default: return RadioTechnology::UNKNOWN;
    }
}

aidlr::network::RegState toRegState(uint8_t s) {
    using RS = aidlr::network::RegState;
    switch (s) {
        case REG_HOME: return RS::REG_HOME;
        case REG_SEARCHING: return RS::NOT_REG_MT_SEARCHING_OP;
        case REG_DENIED: return RS::REG_DENIED;
        case REG_ROAMING: return RS::REG_ROAMING;
        case REG_UNKNOWN: return RS::UNKNOWN;
        default: return RS::NOT_REG_MT_NOT_SEARCHING_OP;
    }
}

int cardState() {
    std::lock_guard<std::mutex> lock(M().mLock);
    switch (M().pinStatus) {
        case PIN_CARD_NOT_PRESENT: return aidlr::sim::CardStatus::STATE_ABSENT;
        case PIN_CARD_ERROR:
        case PIN_INSIDE_PF_ERROR: return aidlr::sim::CardStatus::STATE_ERROR;
        default: return aidlr::sim::CardStatus::STATE_PRESENT;
    }
}

}  // namespace

/* ================================= Config ================================= */

std::vector<aidlr::config::SimSlotStatus> RadioConfig::slots() {
    aidlr::config::SimSlotStatus s;
    s.cardState = cardState();
    aidlr::config::SimPortInfo port;
    {
        std::lock_guard<std::mutex> lock(M().mLock);
        port.iccId = M().iccid;
    }
    port.logicalSlotId = 0;
    port.portActive = true;
    s.portInfo = {port};
    return {s};
}

ScopedAStatus RadioConfig::getHalDeviceCapabilities(int32_t serial) {
    if (mResp) mResp->getHalDeviceCapabilitiesResponse(ok(serial), true);
    return ScopedAStatus::ok();
}

ScopedAStatus RadioConfig::getNumOfLiveModems(int32_t serial) {
    if (mResp) mResp->getNumOfLiveModemsResponse(ok(serial), 1);
    return ScopedAStatus::ok();
}

ScopedAStatus RadioConfig::getPhoneCapability(int32_t serial) {
    aidlr::config::PhoneCapability cap;
    cap.maxActiveData = 1;
    cap.maxActiveInternetData = 1;
    cap.isInternetLingeringSupported = false;
    cap.logicalModemIds = {0};
    cap.maxActiveVoice = 1;
    if (mResp) mResp->getPhoneCapabilityResponse(ok(serial), cap);
    return ScopedAStatus::ok();
}

ScopedAStatus RadioConfig::getSimSlotsStatus(int32_t serial) {
    if (mResp) mResp->getSimSlotsStatusResponse(ok(serial), slots());
    return ScopedAStatus::ok();
}

ScopedAStatus RadioConfig::getSimultaneousCallingSupport(int32_t serial) {
    if (mResp) mResp->getSimultaneousCallingSupportResponse(ok(serial), {});
    return ScopedAStatus::ok();
}

void RadioConfig::onEvent(Event e) {
    if (mInd && (e == Event::SimStatus || e == Event::ModemReset))
        mInd->simSlotsStatusChanged(UNSOL, slots());
}

/* ================================= Modem ================================== */

static aidlr::modem::RadioState radioState() {
    using RS = aidlr::modem::RadioState;
    if (!M().isAvailable()) return RS::UNAVAILABLE;
    return M().radioOn() ? RS::ON : RS::OFF;
}

void RadioModem::onResponseFunctionsSet() {
    mInd->rilConnected(UNSOL);
    mInd->radioStateChanged(UNSOL, radioState());
}

void RadioModem::onEvent(Event e) {
    if (!mInd) return;
    if (e == Event::RadioState) mInd->radioStateChanged(UNSOL, radioState());
    if (e == Event::ModemReset) {
        mInd->modemReset(UNSOL, "modem link lost");
        mInd->radioStateChanged(UNSOL, radioState());
    }
}

ScopedAStatus RadioModem::getBasebandVersion(int32_t serial) {
    std::string v;
    {
        std::lock_guard<std::mutex> lock(M().mLock);
        v = M().baseband;
    }
    if (mResp) mResp->getBasebandVersionResponse(ok(serial), v);
    return ScopedAStatus::ok();
}

ScopedAStatus RadioModem::getImei(int32_t serial) {
    aidlr::modem::ImeiInfo info;
    {
        std::lock_guard<std::mutex> lock(M().mLock);
        info.imei = M().imei;
        info.svn = M().imeisv;
    }
    info.type = aidlr::modem::ImeiInfo::ImeiType::PRIMARY;
    if (mResp) {
        if (info.imei.empty())
            mResp->getImeiResponse(err(serial, RadioError::RADIO_NOT_AVAILABLE), std::nullopt);
        else
            mResp->getImeiResponse(ok(serial), info);
    }
    return ScopedAStatus::ok();
}

ScopedAStatus RadioModem::setRadioPower(int32_t serial, bool powerOn, bool, bool) {
    NEED_MODEM(setRadioPowerResponse);
    bool done = M().setRadioPower(powerOn);
    if (mResp)
        mResp->setRadioPowerResponse(done ? ok(serial) : err(serial, RadioError::GENERIC_FAILURE));
    return ScopedAStatus::ok();
}

ScopedAStatus RadioModem::getModemStackStatus(int32_t serial) {
    if (mResp) mResp->getModemStackStatusResponse(ok(serial), true);
    return ScopedAStatus::ok();
}

ScopedAStatus RadioModem::enableModem(int32_t serial, bool) {
    if (mResp) mResp->enableModemResponse(ok(serial));
    return ScopedAStatus::ok();
}

ScopedAStatus RadioModem::sendDeviceState(int32_t serial, aidlr::modem::DeviceStateType, bool) {
    if (mResp) mResp->sendDeviceStateResponse(ok(serial));
    return ScopedAStatus::ok();
}

/* ================================== SIM =================================== */

ScopedAStatus RadioSim::getIccCardStatus(int32_t serial) {
    using aidlr::sim::AppStatus;
    using aidlr::sim::PinState;
    aidlr::sim::CardStatus cs;
    cs.cardState = cardState();
    cs.universalPinState = PinState::UNKNOWN;
    cs.gsmUmtsSubscriptionAppIndex = -1;
    cs.cdmaSubscriptionAppIndex = -1;
    cs.imsSubscriptionAppIndex = -1;
    uint8_t status, lock, type;
    std::string aidHex;
    {
        std::lock_guard<std::mutex> l(M().mLock);
        status = M().pinStatus;
        lock = M().pinLock;
        type = M().simCardType;
        cs.iccid = M().iccid;
        aidHex = hexString(M().usimAid.data(), M().usimAid.size());
    }
    cs.slotMap.physicalSlotId = 0;
    cs.slotMap.portId = 0;
    if (cs.cardState == aidlr::sim::CardStatus::STATE_PRESENT) {
        AppStatus app;
        app.appType = (type == 2 || !aidHex.empty()) ? AppStatus::APP_TYPE_USIM
                                                     : AppStatus::APP_TYPE_SIM;
        app.aidPtr = aidHex;
        app.pin1 = PinState::ENABLED_NOT_VERIFIED;
        switch (status) {
            case PIN_INIT_COMPLETE:
            case PIN_PB_INIT_COMPLETE:
            case PIN_READY:
                app.appState = AppStatus::APP_STATE_READY;
                app.pin1 = PinState::DISABLED;
                break;
            case PIN_LOCK_SC:
                if (lock == LOCK_SC_PUK_REQ) {
                    app.appState = AppStatus::APP_STATE_PUK;
                    app.pin1 = PinState::ENABLED_BLOCKED;
                } else if (lock == LOCK_SC_CARD_BLOCKED) {
                    app.appState = AppStatus::APP_STATE_PUK;
                    app.pin1 = PinState::ENABLED_PERM_BLOCKED;
                } else {
                    app.appState = AppStatus::APP_STATE_PIN;
                }
                break;
            case PIN_LOCK_PN:
            case PIN_LOCK_PU:
            case PIN_LOCK_PP:
            case PIN_LOCK_PC:
            case PIN_SIM_LOCK_REQUIRED:
                app.appState = AppStatus::APP_STATE_SUBSCRIPTION_PERSO;
                break;
            default:
                app.appState = AppStatus::APP_STATE_DETECTED;
                break;
        }
        cs.applications = {app};
        cs.gsmUmtsSubscriptionAppIndex = 0;
    }
    if (mResp) mResp->getIccCardStatusResponse(ok(serial), cs);
    return ScopedAStatus::ok();
}

void RadioSim::pinRequest(int32_t serial, uint8_t type, const std::string& p1,
                          const std::string& p2, bool puk) {
    // {type, len1, len2, password1[8], password2[8]}
    std::vector<uint8_t> d(19, 0);
    d[0] = type;
    d[1] = std::min<size_t>(p1.size(), 8);
    d[2] = std::min<size_t>(p2.size(), 8);
    memcpy(&d[3], p1.data(), d[1]);
    memcpy(&d[11], p2.data(), d[2]);
    auto resp = mResp;
    M().ipc().send(SEC_PIN_STATUS, SET, d, [resp, serial, puk](const Reply& r) {
        if (!resp) return;
        auto info = r.ok ? ok(serial) : err(serial, RadioError::PASSWORD_INCORRECT);
        if (puk)
            resp->supplyIccPukForAppResponse(info, -1);
        else
            resp->supplyIccPinForAppResponse(info, -1);
        Modem::get().ipc().send(SEC_PIN_STATUS, GET, {});
    });
}

ScopedAStatus RadioSim::supplyIccPinForApp(int32_t serial, const std::string& pin,
                                           const std::string&) {
    NEED_MODEM(supplyIccPinForAppResponse, -1);
    pinRequest(serial, PIN_TYPE_PIN1, pin, "", false);
    return ScopedAStatus::ok();
}

ScopedAStatus RadioSim::supplyIccPukForApp(int32_t serial, const std::string& puk,
                                           const std::string& pin, const std::string&) {
    NEED_MODEM(supplyIccPukForAppResponse, -1);
    // With a PUK the second password is the new PIN.
    pinRequest(serial, PIN_TYPE_PIN1, puk, pin, true);
    return ScopedAStatus::ok();
}

ScopedAStatus RadioSim::getImsiForApp(int32_t serial, const std::string&) {
    std::string imsi;
    {
        std::lock_guard<std::mutex> lock(M().mLock);
        imsi = M().imsi;
    }
    if (!imsi.empty()) {
        if (mResp) mResp->getImsiForAppResponse(ok(serial), imsi);
        return ScopedAStatus::ok();
    }
    NEED_MODEM(getImsiForAppResponse, "");
    auto resp = mResp;
    M().ipc().send(MISC_ME_IMSI, GET, {}, [resp, serial](const Reply& r) {
        std::string s;
        if (r.ok && !r.msg.data.empty())
            s.assign(r.msg.data.begin() + 1,
                     r.msg.data.begin() + 1 + std::min<size_t>(r.msg.data[0], r.msg.data.size() - 1));
        if (resp) resp->getImsiForAppResponse(s.empty() ? err(serial, RadioError::SIM_ERR) : ok(serial), s);
    });
    return ScopedAStatus::ok();
}

// USIM FCP template (62 ..) -> 2G GET RESPONSE layout that IccFileHandler parses
// (stock libsec-ril ConvertToSimResponse).
static std::vector<uint8_t> fcpToSimResponse(const uint8_t* d, size_t n) {
    std::vector<uint8_t> r(15, 0);
    size_t i = 2, end = std::min<size_t>(n, 2 + (size_t)d[1]);
    unsigned size = 0, recLen = 0, nRec = 0;
    bool df = false;
    uint8_t structure = 0;
    while (i + 2 <= end) {
        uint8_t tag = d[i], len = d[i + 1];
        const uint8_t* v = d + i + 2;
        if (i + 2 + len > end) break;
        switch (tag) {
            case 0x82:
                if (len >= 1) {
                    if ((v[0] & 0x38) == 0x38) df = true;
                    else if ((v[0] & 0x07) == 0x02) structure = 1;
                    else if ((v[0] & 0x07) == 0x06) structure = 3;
                }
                if (len >= 5) { recLen = (v[2] << 8) | v[3]; nRec = v[4]; }
                break;
            case 0x83:
                if (len >= 2) { r[4] = v[0]; r[5] = v[1]; }
                break;
            case 0x80:
                if (len >= 2) size = (v[0] << 8) | v[1];
                break;
        }
        i += 2 + len;
    }
    if (structure && !size) size = recLen * nRec;
    r[2] = size >> 8;
    r[3] = size & 0xff;
    r[6] = df ? 0x02 : 0x04;
    r[11] = 0x05;
    r[12] = 0x02;
    r[13] = structure;
    r[14] = recLen & 0xff;
    return r;
}

// SEC_RSIM_ACCESS (stock IpcProtocol41::IpcTxGetRsimWithAid):
// {cmd, apptype, aidlen, aid[16], u16 fileid, npath, u16 path[6], p1, p2, p3, data}
// apptype 6 = no AID, 0 = USIM app. Response {sw1, sw2, len, data}.
ScopedAStatus RadioSim::iccIoForApp(int32_t serial, const aidlr::sim::IccIo& io) {
    NEED_MODEM(iccIoForAppResponse, {});
    auto aid = fromHex(io.aid);
    if (aid.empty()) {
        std::lock_guard<std::mutex> l(M().mLock);
        aid = M().usimAid;
    }
    auto path = fromHex(io.path);
    std::vector<uint8_t> d(37, 0);
    d[0] = (uint8_t)io.command;
    d[1] = 0;  // USIM card: stock apptype 0 (6 only without any UICC app)
    d[2] = (uint8_t)std::min<size_t>(aid.size(), 16);
    std::copy(aid.begin(), aid.begin() + d[2], d.begin() + 3);
    d[19] = (uint8_t)io.fileId;
    d[20] = (uint8_t)(io.fileId >> 8);
    size_t np = std::min<size_t>(path.size() / 2, 6);
    d[21] = (uint8_t)np;
    for (size_t k = 0; k < np; k++) {  // u16 LE file ids
        d[22 + 2 * k] = path[2 * k + 1];
        d[23 + 2 * k] = path[2 * k];
    }
    d[34] = (uint8_t)io.p1;
    d[35] = (uint8_t)io.p2;
    d[36] = (uint8_t)io.p3;
    auto payload = fromHex(io.data);
    d.insert(d.end(), payload.begin(), payload.end());
    auto resp = mResp;
    int cmd = io.command, fid = io.fileId;
    M().ipc().send(SEC_RSIM_ACCESS, GET, d, [resp, serial, cmd, fid](const Reply& r) {
        aidlr::sim::IccIoResult res;
        if (r.ok && r.msg.data.size() >= 3) {
            res.sw1 = r.msg.data[0];
            res.sw2 = r.msg.data[1];
            size_t len = std::min<size_t>(r.msg.data[2], r.msg.data.size() - 3);
            const uint8_t* p = r.msg.data.data() + 3;
            if (cmd == RSIM_GET_RESPONSE && len >= 2 && p[0] == 0x62) {
                auto conv = fcpToSimResponse(p, len);
                res.simResponse = hexString(conv.data(), conv.size());
            } else {
                res.simResponse = hexString(p, len);
            }
        }
        LOG(INFO) << "SIM_IO raw: " << hexString(r.msg.data.data(), std::min<size_t>(r.msg.data.size(), 24));
        LOG(INFO) << "SIM_IO " << std::hex << cmd << " " << fid << ": ok=" << r.ok << " res=" << r.phoneRes
                  << " sw=" << res.sw1 << "/" << res.sw2 << " " << res.simResponse;
        if (resp) resp->iccIoForAppResponse(r.ok ? ok(serial) : err(serial, RadioError::SIM_ERR), res);
    });
    return ScopedAStatus::ok();
}

ScopedAStatus RadioSim::areUiccApplicationsEnabled(int32_t serial) {
    if (mResp) mResp->areUiccApplicationsEnabledResponse(ok(serial), true);
    return ScopedAStatus::ok();
}

ScopedAStatus RadioSim::setUiccSubscription(int32_t serial, const aidlr::sim::SelectUiccSub&) {
    if (mResp) mResp->setUiccSubscriptionResponse(ok(serial));
    return ScopedAStatus::ok();
}

ScopedAStatus RadioSim::getFacilityLockForApp(int32_t serial, const std::string& facility,
                                              const std::string&, int32_t, const std::string&) {
    // Only the SIM PIN lock state is known (from the PIN status).
    int enabled = 0;
    if (facility == "SC") {
        std::lock_guard<std::mutex> lock(M().mLock);
        enabled = M().pinStatus == PIN_LOCK_SC ? 1 : 0;
    }
    if (mResp) mResp->getFacilityLockForAppResponse(ok(serial), enabled);
    return ScopedAStatus::ok();
}

void RadioSim::onEvent(Event e, const std::vector<uint8_t>& payload) {
    if (mInd && (e == Event::SimStatus || e == Event::ModemReset)) mInd->simStatusChanged(UNSOL);
    if (mInd && e == Event::StkCommand && !payload.empty())
        mInd->stkProactiveCommand(UNSOL, hexString(payload.data(), payload.size()));
}

ScopedAStatus RadioSim::reportStkServiceIsRunning(int32_t serial) {
    if (mResp) mResp->reportStkServiceIsRunningResponse(ok(serial));
    M().stkServiceRunning();
    return ScopedAStatus::ok();
}

// SAT_PROACTIVE_CMD GET {u8 len, terminal response} zero padded to 513 bytes (stock).
ScopedAStatus RadioSim::sendTerminalResponseToSim(int32_t serial, const std::string& contents) {
    NEED_MODEM(sendTerminalResponseToSimResponse);
    auto tr = fromHex(contents);
    std::vector<uint8_t> d(513, 0);
    d[0] = (uint8_t)std::min<size_t>(tr.size(), 255);
    std::copy(tr.begin(), tr.begin() + d[0], d.begin() + 1);
    auto resp = mResp;
    M().ipc().send(SAT_PROACTIVE_CMD, GET, d, [resp, serial](const Reply& r) {
        LOG(INFO) << "STK TR -> " << hexString(r.msg.data.data(), std::min<size_t>(r.msg.data.size(), 4));
        if (resp) resp->sendTerminalResponseToSimResponse(ok(serial));
    });
    return ScopedAStatus::ok();
}

// SAT_ENVELOPE_CMD EXEC {u8 len, envelope} zero padded to 257 bytes (stock).
static void sendEnvelopeIpc(const std::string& contents, std::function<void(const Reply&)> cb) {
    auto env = fromHex(contents);
    std::vector<uint8_t> d(257, 0);
    d[0] = (uint8_t)std::min<size_t>(env.size(), 255);
    std::copy(env.begin(), env.begin() + d[0], d.begin() + 1);
    M().ipc().send(SAT_ENVELOPE_CMD, EXEC, d, cb);
}

ScopedAStatus RadioSim::sendEnvelope(int32_t serial, const std::string& contents) {
    NEED_MODEM(sendEnvelopeResponse, {});
    auto resp = mResp;
    sendEnvelopeIpc(contents, [resp, serial](const Reply&) {
        if (resp) resp->sendEnvelopeResponse(ok(serial), {});
    });
    return ScopedAStatus::ok();
}

ScopedAStatus RadioSim::sendEnvelopeWithStatus(int32_t serial, const std::string& contents) {
    NEED_MODEM(sendEnvelopeWithStatusResponse, {});
    auto resp = mResp;
    sendEnvelopeIpc(contents, [resp, serial](const Reply&) {
        aidlr::sim::IccIoResult res;
        res.sw1 = 0x90;
        res.sw2 = 0x00;
        if (resp) resp->sendEnvelopeWithStatusResponse(ok(serial), res);
    });
    return ScopedAStatus::ok();
}

/* ================================ Network ================================= */

aidlr::network::RegStateResult RadioNetwork::regState(const RegInfo& r, bool data) {
    aidlr::network::RegStateResult res;
    res.regState = toRegState(r.status);
    res.rat = toRat(r.act);
    std::string plmn;
    {
        std::lock_guard<std::mutex> lock(M().mLock);
        plmn = M().plmn;
    }
    bool registered = res.regState == aidlr::network::RegState::REG_HOME ||
                      res.regState == aidlr::network::RegState::REG_ROAMING;
    if (registered) res.registeredPlmn = plmn;
    std::string mcc = plmn.size() >= 5 ? plmn.substr(0, 3) : "";
    std::string mnc = plmn.size() >= 5 ? plmn.substr(3) : "";
    aidlr::network::OperatorInfo op;
    op.operatorNumeric = plmn;
    if (res.rat == RadioTechnology::LTE) {
        aidlr::network::CellIdentityLte c;
        c.mcc = mcc;
        c.mnc = mnc;
        c.ci = r.cid;
        c.pci = 0x7fffffff;
        c.tac = r.lac;
        c.earfcn = 0x7fffffff;
        c.operatorNames = op;
        c.bandwidth = 0x7fffffff;
        res.cellIdentity.set<aidlr::network::CellIdentity::lte>(c);
        aidlr::network::EutranRegistrationInfo eu;
        res.accessTechnologySpecificInfo
                .set<aidlr::network::AccessTechnologySpecificInfo::eutranInfo>(eu);
    } else if (res.rat == RadioTechnology::UMTS || res.rat == RadioTechnology::HSDPA ||
               res.rat == RadioTechnology::HSUPA || res.rat == RadioTechnology::HSPA ||
               res.rat == RadioTechnology::HSPAP) {
        aidlr::network::CellIdentityWcdma c;
        c.mcc = mcc;
        c.mnc = mnc;
        c.lac = r.lac;
        c.cid = r.cid;
        c.psc = 0x7fffffff;
        c.uarfcn = 0x7fffffff;
        c.operatorNames = op;
        res.cellIdentity.set<aidlr::network::CellIdentity::wcdma>(c);
    } else if (res.rat != RadioTechnology::UNKNOWN) {
        aidlr::network::CellIdentityGsm c;
        c.mcc = mcc;
        c.mnc = mnc;
        c.lac = r.lac;
        c.cid = r.cid;
        c.arfcn = 0x7fffffff;
        c.bsic = (int8_t)0xff;
        c.operatorNames = op;
        res.cellIdentity.set<aidlr::network::CellIdentity::gsm>(c);
    }
    (void)data;
    return res;
}

aidlr::network::SignalStrength RadioNetwork::signalStrength() {
    Signal s;
    uint8_t act;
    {
        std::lock_guard<std::mutex> lock(M().mLock);
        s = M().signal;
        act = M().dataReg.act ? M().dataReg.act : M().voiceReg.act;
    }
    constexpr int U = 0x7fffffff;
    aidlr::network::SignalStrength ss;
    ss.gsm = {99, U, U};
    ss.cdma = {U, U};
    ss.evdo = {U, U, U};
    ss.lte = {99, U, U, U, U, U, U};
    ss.tdscdma = {U, U, U};
    ss.wcdma = {99, U, U, U};
    ss.nr = {U, U, U, U, U, U, U, {}, U};
    RadioTechnology rat = toRat(act);
    if (rat == RadioTechnology::LTE) {
        ss.lte.signalStrength = s.gsmAsu;
        ss.lte.rsrp = s.lteRsrp;
        ss.lte.rsrq = s.lteRsrq;
        ss.lte.rssnr = s.lteRssnr;
    } else if (rat == RadioTechnology::GSM || rat == RadioTechnology::GPRS ||
               rat == RadioTechnology::EDGE) {
        ss.gsm.signalStrength = s.gsmAsu;
    } else {
        ss.wcdma.signalStrength = s.gsmAsu;
    }
    return ss;
}

ScopedAStatus RadioNetwork::getVoiceRegistrationState(int32_t serial) {
    RegInfo r;
    {
        std::lock_guard<std::mutex> lock(M().mLock);
        r = M().voiceReg;
    }
    if (mResp) mResp->getVoiceRegistrationStateResponse(ok(serial), regState(r, false));
    return ScopedAStatus::ok();
}

ScopedAStatus RadioNetwork::getDataRegistrationState(int32_t serial) {
    RegInfo r;
    {
        std::lock_guard<std::mutex> lock(M().mLock);
        r = M().dataReg;
    }
    if (mResp) mResp->getDataRegistrationStateResponse(ok(serial), regState(r, true));
    return ScopedAStatus::ok();
}

ScopedAStatus RadioNetwork::getOperator(int32_t serial) {
    std::string plmn;
    {
        std::lock_guard<std::mutex> lock(M().mLock);
        plmn = M().plmn;
    }
    // The framework names the operator from the numeric PLMN when the
    // long/short names are empty.
    if (mResp) mResp->getOperatorResponse(ok(serial), "", "", plmn);
    return ScopedAStatus::ok();
}

ScopedAStatus RadioNetwork::getSignalStrength(int32_t serial) {
    if (mResp) mResp->getSignalStrengthResponse(ok(serial), signalStrength());
    return ScopedAStatus::ok();
}

ScopedAStatus RadioNetwork::getNetworkSelectionMode(int32_t serial) {
    if (mResp) mResp->getNetworkSelectionModeResponse(ok(serial), false);
    return ScopedAStatus::ok();
}

ScopedAStatus RadioNetwork::setNetworkSelectionModeAutomatic(int32_t serial) {
    NEED_MODEM(setNetworkSelectionModeAutomaticResponse);
    auto resp = mResp;
    // NET_PLMN_SEL SET {mode = automatic, plmn[6] = '#', act}
    std::vector<uint8_t> d = {0x02, '#', '#', '#', '#', '#', '#', 0xff};
    M().ipc().send(NET_PLMN_SEL, SET, d, [resp, serial](const Reply& r) {
        if (resp) resp->setNetworkSelectionModeAutomaticResponse(fromReply(serial, r));
    });
    return ScopedAStatus::ok();
}

ScopedAStatus RadioNetwork::getAllowedNetworkTypesBitmap(int32_t serial) {
    if (mResp) mResp->getAllowedNetworkTypesBitmapResponse(ok(serial), mAllowedTypes);
    return ScopedAStatus::ok();
}

ScopedAStatus RadioNetwork::setAllowedNetworkTypesBitmap(int32_t serial, int32_t bitmap) {
    mAllowedTypes = bitmap;
    if (mResp) mResp->setAllowedNetworkTypesBitmapResponse(ok(serial));
    return ScopedAStatus::ok();
}

ScopedAStatus RadioNetwork::setIndicationFilter(int32_t serial, int32_t) {
    if (mResp) mResp->setIndicationFilterResponse(ok(serial));
    return ScopedAStatus::ok();
}

ScopedAStatus RadioNetwork::setSignalStrengthReportingCriteria(
        int32_t serial, const std::vector<aidlr::network::SignalThresholdInfo>&) {
    if (mResp) mResp->setSignalStrengthReportingCriteriaResponse(ok(serial));
    return ScopedAStatus::ok();
}

ScopedAStatus RadioNetwork::setLinkCapacityReportingCriteria(int32_t serial, int32_t, int32_t,
                                                             int32_t, const std::vector<int32_t>&,
                                                             const std::vector<int32_t>&,
                                                             aidlr::AccessNetwork) {
    if (mResp) mResp->setLinkCapacityReportingCriteriaResponse(ok(serial));
    return ScopedAStatus::ok();
}

ScopedAStatus RadioNetwork::getCellInfoList(int32_t serial) {
    if (mResp) mResp->getCellInfoListResponse(ok(serial), {});
    return ScopedAStatus::ok();
}

ScopedAStatus RadioNetwork::setCellInfoListRate(int32_t serial, int32_t) {
    if (mResp) mResp->setCellInfoListRateResponse(ok(serial));
    return ScopedAStatus::ok();
}

ScopedAStatus RadioNetwork::getUsageSetting(int32_t serial) {
    if (mResp)
        mResp->getUsageSettingResponse(ok(serial), aidlr::network::UsageSetting::VOICE_CENTRIC);
    return ScopedAStatus::ok();
}

ScopedAStatus RadioNetwork::isNrDualConnectivityEnabled(int32_t serial) {
    if (mResp) mResp->isNrDualConnectivityEnabledResponse(ok(serial), false);
    return ScopedAStatus::ok();
}

void RadioNetwork::onEvent(Event e) {
    if (!mInd) return;
    if (e == Event::NetworkState || e == Event::ModemReset || e == Event::RadioState)
        mInd->networkStateChanged(UNSOL);
    if (e == Event::Signal) mInd->currentSignalStrength(UNSOL, signalStrength());
}

/* ================================= Voice ================================== */

ScopedAStatus RadioVoice::dial(int32_t serial, const aidlr::voice::Dial& dialInfo) {
    NEED_MODEM(dialResponse);
    // {u16 call type, identity, length, prefix, number[87]}, 92 bytes
    std::vector<uint8_t> d(92, 0);
    std::string num = dialInfo.address;
    uint8_t prefix = PREFIX_UNKNOWN;
    if (!num.empty() && num[0] == '+') {
        prefix = PREFIX_INTL;
        num = num.substr(1);
    }
    num = num.substr(0, 82);
    d[0] = CALL_TYPE_VOICE & 0xff;
    d[1] = CALL_TYPE_VOICE >> 8;
    d[2] = dialInfo.clir;
    d[3] = num.size();
    d[4] = prefix;
    memcpy(&d[5], num.data(), num.size());
    auto resp = mResp;
    M().ipc().send(CALL_OUTGOING, EXEC, d, [resp, serial](const Reply& r) {
        if (resp) resp->dialResponse(fromReply(serial, r));
    });
    return ScopedAStatus::ok();
}

ScopedAStatus RadioVoice::emergencyDial(int32_t serial, const aidlr::voice::Dial& dialInfo,
                                        int32_t, const std::vector<std::string>&,
                                        aidlr::voice::EmergencyCallRouting, bool, bool) {
    NEED_MODEM(emergencyDialResponse);
    std::vector<uint8_t> d(92, 0);
    std::string num = dialInfo.address.substr(0, 82);
    d[0] = 0x00;
    d[1] = 0x07;  // emergency call type (0x0700)
    d[3] = num.size();
    d[4] = PREFIX_UNKNOWN;
    memcpy(&d[5], num.data(), num.size());
    auto resp = mResp;
    M().ipc().send(CALL_OUTGOING, EXEC, d, [resp, serial](const Reply& r) {
        if (resp) resp->emergencyDialResponse(fromReply(serial, r));
    });
    return ScopedAStatus::ok();
}

ScopedAStatus RadioVoice::getCurrentCalls(int32_t serial) {
    NEED_MODEM(getCurrentCallsResponse, {});
    auto resp = mResp;
    M().refreshCalls([resp, serial] {
        std::vector<aidlr::voice::Call> out;
        {
            std::lock_guard<std::mutex> lock(Modem::get().mLock);
            for (auto& c : Modem::get().calls) {
                aidlr::voice::Call call;
                call.state = c.state;
                call.index = c.id;
                call.toa = c.toa;
                call.isMpty = c.isMpty;
                call.isMT = c.isMt;
                call.isVoice = c.isVoice;
                call.number = c.number;
                call.numberPresentation = c.number.empty()
                                                  ? aidlr::voice::Call::PRESENTATION_UNKNOWN
                                                  : aidlr::voice::Call::PRESENTATION_ALLOWED;
                call.namePresentation = aidlr::voice::Call::PRESENTATION_UNKNOWN;
                out.push_back(call);
            }
        }
        if (resp) resp->getCurrentCallsResponse(ok(serial), out);
    });
    return ScopedAStatus::ok();
}

void RadioVoice::manage(int32_t serial, uint8_t op, uint8_t id,
                        ndk::ScopedAStatus (aidlr::voice::IRadioVoiceResponse::*fn)(const RadioResponseInfo&)) {
    // SS_MANAGE_CALL SET {op, call id, length, number[82]}
    std::vector<uint8_t> d(85, 0);
    d[0] = op;
    d[1] = id;
    auto resp = mResp;
    M().ipc().send(SS_MANAGE_CALL, SET, d, [resp, serial, fn](const Reply& r) {
        if (resp) ((*resp).*fn)(fromReply(serial, r));
    });
}

ScopedAStatus RadioVoice::hangup(int32_t serial, int32_t gsmIndex) {
    NEED_MODEM(hangupConnectionResponse);
    size_t n;
    {
        std::lock_guard<std::mutex> lock(M().mLock);
        n = M().calls.size();
    }
    if (n <= 1) {
        auto resp = mResp;
        M().ipc().send(CALL_RELEASE, EXEC, {}, [resp, serial](const Reply& r) {
            if (resp) resp->hangupConnectionResponse(fromReply(serial, r));
        });
    } else {
        manage(serial, MANAGE_RELEASE_SPECIFIC, gsmIndex,
               &aidlr::voice::IRadioVoiceResponse::hangupConnectionResponse);
    }
    return ScopedAStatus::ok();
}

ScopedAStatus RadioVoice::hangupWaitingOrBackground(int32_t serial) {
    NEED_MODEM(hangupWaitingOrBackgroundResponse);
    manage(serial, MANAGE_RELEASE_ALL_HELD, 0,
           &aidlr::voice::IRadioVoiceResponse::hangupWaitingOrBackgroundResponse);
    return ScopedAStatus::ok();
}

ScopedAStatus RadioVoice::hangupForegroundResumeBackground(int32_t serial) {
    NEED_MODEM(hangupForegroundResumeBackgroundResponse);
    manage(serial, MANAGE_RELEASE_ACTIVE_ACCEPT_HELD, 0,
           &aidlr::voice::IRadioVoiceResponse::hangupForegroundResumeBackgroundResponse);
    return ScopedAStatus::ok();
}

ScopedAStatus RadioVoice::switchWaitingOrHoldingAndActive(int32_t serial) {
    NEED_MODEM(switchWaitingOrHoldingAndActiveResponse);
    manage(serial, MANAGE_HOLD_ACTIVE_ACCEPT_HELD, 0,
           &aidlr::voice::IRadioVoiceResponse::switchWaitingOrHoldingAndActiveResponse);
    return ScopedAStatus::ok();
}

ScopedAStatus RadioVoice::conference(int32_t serial) {
    NEED_MODEM(conferenceResponse);
    manage(serial, MANAGE_CONFERENCE, 0, &aidlr::voice::IRadioVoiceResponse::conferenceResponse);
    return ScopedAStatus::ok();
}

ScopedAStatus RadioVoice::acceptCall(int32_t serial) {
    NEED_MODEM(acceptCallResponse);
    auto resp = mResp;
    M().ipc().send(CALL_ANSWER, EXEC, {}, [resp, serial](const Reply& r) {
        if (resp) resp->acceptCallResponse(fromReply(serial, r));
    });
    return ScopedAStatus::ok();
}

ScopedAStatus RadioVoice::rejectCall(int32_t serial) {
    NEED_MODEM(rejectCallResponse);
    auto resp = mResp;
    M().ipc().send(CALL_RELEASE, EXEC, {}, [resp, serial](const Reply& r) {
        if (resp) resp->rejectCallResponse(fromReply(serial, r));
    });
    return ScopedAStatus::ok();
}

ScopedAStatus RadioVoice::getLastCallFailCause(int32_t serial) {
    aidlr::voice::LastCallFailCauseInfo info;
    info.causeCode = static_cast<aidlr::voice::LastCallFailCause>(M().lastCallFailCause);
    if (mResp) mResp->getLastCallFailCauseResponse(ok(serial), info);
    return ScopedAStatus::ok();
}

ScopedAStatus RadioVoice::sendDtmf(int32_t serial, const std::string& s) {
    NEED_MODEM(sendDtmfResponse);
    // CALL_CONT_DTMF start/stop per digit
    for (char c : s) {
        M().ipc().send(CALL_CONT_DTMF, SET, {0x01, (uint8_t)c});
        M().ipc().send(CALL_CONT_DTMF, SET, {0x02, 0x00});
    }
    if (mResp) mResp->sendDtmfResponse(ok(serial));
    return ScopedAStatus::ok();
}

ScopedAStatus RadioVoice::startDtmf(int32_t serial, const std::string& s) {
    NEED_MODEM(startDtmfResponse);
    auto resp = mResp;
    M().ipc().send(CALL_CONT_DTMF, SET, {0x01, (uint8_t)(s.empty() ? '0' : s[0])},
                   [resp, serial](const Reply& r) {
                       if (resp) resp->startDtmfResponse(fromReply(serial, r));
                   });
    return ScopedAStatus::ok();
}

ScopedAStatus RadioVoice::stopDtmf(int32_t serial) {
    NEED_MODEM(stopDtmfResponse);
    auto resp = mResp;
    M().ipc().send(CALL_CONT_DTMF, SET, {0x02, 0x00}, [resp, serial](const Reply& r) {
        if (resp) resp->stopDtmfResponse(fromReply(serial, r));
    });
    return ScopedAStatus::ok();
}

ScopedAStatus RadioVoice::setMute(int32_t serial, bool enable) {
    mMute = enable;
    if (M().isAvailable()) M().ipc().send(SND_MIC_MUTE_CTRL, SET, {(uint8_t)(enable ? 1 : 0)});
    if (mResp) mResp->setMuteResponse(ok(serial));
    return ScopedAStatus::ok();
}

ScopedAStatus RadioVoice::getMute(int32_t serial) {
    if (mResp) mResp->getMuteResponse(ok(serial), mMute);
    return ScopedAStatus::ok();
}

ScopedAStatus RadioVoice::getClir(int32_t serial) {
    // n = 0 (subscription default), m = 4 (unknown)
    if (mResp) mResp->getClirResponse(ok(serial), 0, 4);
    return ScopedAStatus::ok();
}

ScopedAStatus RadioVoice::getTtyMode(int32_t serial) {
    if (mResp) mResp->getTtyModeResponse(ok(serial), aidlr::voice::TtyMode::OFF);
    return ScopedAStatus::ok();
}

ScopedAStatus RadioVoice::setTtyMode(int32_t serial, aidlr::voice::TtyMode) {
    if (mResp) mResp->setTtyModeResponse(ok(serial));
    return ScopedAStatus::ok();
}

ScopedAStatus RadioVoice::isVoNrEnabled(int32_t serial) {
    if (mResp) mResp->isVoNrEnabledResponse(ok(serial), false);
    return ScopedAStatus::ok();
}

ScopedAStatus RadioVoice::getPreferredVoicePrivacy(int32_t serial) {
    if (mResp) mResp->getPreferredVoicePrivacyResponse(ok(serial), false);
    return ScopedAStatus::ok();
}

void RadioVoice::onEvent(Event e) {
    if (!mInd) return;
    if (e == Event::CallState || e == Event::ModemReset) mInd->callStateChanged(UNSOL);
    if (e == Event::Ring) mInd->callRing(UNSOL, true, {});
}

/* =============================== Messaging ================================ */

void RadioMessaging::send(int32_t serial, const aidlr::messaging::GsmSmsMessage& message,
                          bool more) {
    // {type = outgoing, msg type, 0, length} + smsc (length prefixed) + pdu
    auto smsc = fromHex(message.smscPdu);
    auto pdu = fromHex(message.pdu);
    if (smsc.empty()) smsc = {0x00};  // modem uses the SIM's service centre
    std::vector<uint8_t> d = {0x02, (uint8_t)(more ? 0x01 : 0x02), 0x00,
                              (uint8_t)(smsc.size() + pdu.size())};
    d.insert(d.end(), smsc.begin(), smsc.end());
    d.insert(d.end(), pdu.begin(), pdu.end());
    auto resp = mResp;
    M().ipc().send(SMS_SEND_MSG, EXEC, d, [resp, serial, more](const Reply& r) {
        aidlr::messaging::SendSmsResult res;
        res.messageRef = r.msg.u8(3);
        res.errorCode = -1;
        bool ok2 = r.ok && (r.msg.command != SMS_SEND_MSG || r.msg.u16(1) == 0);
        auto info = ok2 ? ok(serial) : err(serial, RadioError::GENERIC_FAILURE);
        if (!resp) return;
        if (more)
            resp->sendSmsExpectMoreResponse(info, res);
        else
            resp->sendSmsResponse(info, res);
    });
}

ScopedAStatus RadioMessaging::sendSms(int32_t serial,
                                      const aidlr::messaging::GsmSmsMessage& message) {
    NEED_MODEM(sendSmsResponse, {});
    send(serial, message, false);
    return ScopedAStatus::ok();
}

ScopedAStatus RadioMessaging::sendSmsExpectMore(int32_t serial,
                                                const aidlr::messaging::GsmSmsMessage& message) {
    NEED_MODEM(sendSmsExpectMoreResponse, {});
    send(serial, message, true);
    return ScopedAStatus::ok();
}

ScopedAStatus RadioMessaging::acknowledgeLastIncomingGsmSms(
        int32_t serial, bool success, aidlr::messaging::SmsAcknowledgeFailCause cause) {
    NEED_MODEM(acknowledgeLastIncomingGsmSmsResponse);
    uint16_t ack = success ? 0x0000
                           : (cause == aidlr::messaging::SmsAcknowledgeFailCause::MEMORY_CAPACITY_EXCEEDED
                                      ? 0x8080
                                      : 0x806f);
    M().ipc().send(SMS_DELIVER_REPORT, EXEC,
                   {0x02, (uint8_t)ack, (uint8_t)(ack >> 8), mLastId, 0x00});
    if (mResp) mResp->acknowledgeLastIncomingGsmSmsResponse(ok(serial));
    return ScopedAStatus::ok();
}

ScopedAStatus RadioMessaging::getSmscAddress(int32_t serial) {
    NEED_MODEM(getSmscAddressResponse, "");
    auto resp = mResp;
    M().ipc().send(SMS_SVC_CENTER_ADDR, GET, {}, [resp, serial](const Reply& r) {
        std::string s;
        if (r.ok && !r.msg.data.empty()) {
            size_t len = std::min<size_t>(r.msg.data[0], r.msg.data.size() - 1);
            s.assign(r.msg.data.begin() + 1, r.msg.data.begin() + 1 + len);
            s = ::android::base::Trim(std::string(s.c_str()));
        }
        if (resp) resp->getSmscAddressResponse(fromReply(serial, r), s);
    });
    return ScopedAStatus::ok();
}

ScopedAStatus RadioMessaging::reportSmsMemoryStatus(int32_t serial, bool available) {
    if (M().isAvailable())
        M().ipc().send(SMS_MEM_STATUS, SET, {(uint8_t)(available ? 1 : 2)});
    if (mResp) mResp->reportSmsMemoryStatusResponse(ok(serial));
    return ScopedAStatus::ok();
}

void RadioMessaging::onEvent(Event e, const std::vector<uint8_t>& payload) {
    if (e != Event::NewSms || payload.empty() || !mInd) return;
    mLastId = payload[0];
    mInd->newSms(UNSOL, std::vector<uint8_t>(payload.begin() + 1, payload.end()));
}

/* ================================== Data ================================== */

ScopedAStatus RadioData::getDataCallList(int32_t serial) {
    if (mResp) mResp->getDataCallListResponse(ok(serial), {});
    return ScopedAStatus::ok();
}

ScopedAStatus RadioData::setDataAllowed(int32_t serial, bool) {
    if (mResp) mResp->setDataAllowedResponse(ok(serial));
    return ScopedAStatus::ok();
}

ScopedAStatus RadioData::setInitialAttachApn(int32_t serial,
                                             const std::optional<aidlr::data::DataProfileInfo>&) {
    if (mResp) mResp->setInitialAttachApnResponse(ok(serial));
    return ScopedAStatus::ok();
}

ScopedAStatus RadioData::setDataProfile(int32_t serial,
                                        const std::vector<aidlr::data::DataProfileInfo>&) {
    if (mResp) mResp->setDataProfileResponse(ok(serial));
    return ScopedAStatus::ok();
}

}  // namespace android::hardware::radio::samsung
