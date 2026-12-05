/*
 * SPDX-FileCopyrightText: 2026 The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 *
 * XMM7160 modem state shared by the IRadio* services: boots the modem,
 * owns the IPC channel and the RFS server, caches state the framework polls
 * and fans unsolicited events out to the services.
 */

#pragma once

#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "ipc/IpcClient.h"
#include "ipc/SipcLink.h"
#include "VoiceAudio.h"

namespace android::hardware::radio::samsung {

struct CallEntry {
    int id;
    int state;      // AIDL Call::STATE_*
    bool isMt;
    bool isMpty;
    bool isVoice;
    std::string number;
    int toa;        // 0x91 international, 0x81 unknown
};

struct RegInfo {
    uint8_t status = 0;   // ipc REG_*
    uint8_t act = 0;      // ipc ACT_*
    uint16_t lac = 0;
    uint32_t cid = 0;
    uint8_t rejectCause = 0;
};

struct Signal {
    int gsmAsu = 99;              // 0..31, 99 unknown
    int lteRsrp = 0x7fffffff;     // dBm (positive in AIDL)
    int lteRsrq = 0x7fffffff;
    int lteRssnr = 0x7fffffff;
};

enum class Event {
    RadioState,      // power state changed
    SimStatus,       // PIN status changed
    NetworkState,    // registration/operator changed
    Signal,
    CallState,
    Ring,
    NewSms,          // pdu in payload
    StkCommand,      // proactive command BER-TLV in payload
    ModemReset,
};

class Modem {
  public:
    using Listener = std::function<void(Event, const std::vector<uint8_t>&)>;

    static Modem& get();
    void start();
    void addListener(Listener l);

    ipc::IpcClient& ipc() { return mIpc; }
    bool isAvailable() const { return mAvailable; }

    // Radio power
    bool radioOn() const { return mRadioOn; }
    bool setRadioPower(bool on);

    // Cached state (guarded by mLock)
    std::mutex mLock;
    uint8_t pinStatus = ipc::PIN_CARD_NOT_PRESENT;
    uint8_t pinLock = 0;
    uint8_t simCardType = 0;   // 1 SIM, 2 USIM
    std::string imsi, imei, imeisv, baseband, iccid;
    std::vector<uint8_t> usimAid;   // from SEC_SIMAPPS_INFO, sent with every RSIM access
    bool stkRunning = false;
    std::vector<std::vector<uint8_t>> stkPending;  // proactive cmds before STK service runs
    RegInfo voiceReg, dataReg;
    std::string plmn;          // MCC+MNC
    std::string operatorLong, operatorShort;
    Signal signal;
    std::vector<CallEntry> calls;
    int lastCallFailCause = 16;  // NORMAL

    void refreshCalls(std::function<void()> done = nullptr);
    void refreshRegistration();
    std::string nvPath() const { return "/efs/nv_data.bin"; }

  private:
    Modem() = default;
    void mainLoop();
    void onUnsol(const ipc::Message& m);
    void notify(Event e, const std::vector<uint8_t>& payload = {});
    void initAfterPowerUp();
    void querySim();
  public:
    void querySimApps();
    void readIccid();
    void stkServiceRunning();
  private:
    void audioLoop();
    void updateCallAudio();

    ipc::SipcLink mLink;
    ipc::IpcClient mIpc;
    std::thread mThread, mAudioThread;
    std::vector<Listener> mListeners;
    std::mutex mListenerLock;
    bool mAvailable = false;
    bool mRadioOn = false;
    bool mClockOn = false;
    VoiceAudio mVoice;
    bool mWideband = false;
};

}  // namespace android::hardware::radio::samsung
