/*
 * SPDX-FileCopyrightText: 2026 The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include "Modem.h"
#include "gen/RadioBases.h"

namespace android::hardware::radio::samsung {

namespace aidlr = ::aidl::android::hardware::radio;

class RadioConfig : public RadioConfigBase {
  public:
    ndk::ScopedAStatus getHalDeviceCapabilities(int32_t serial) override;
    ndk::ScopedAStatus getNumOfLiveModems(int32_t serial) override;
    ndk::ScopedAStatus getPhoneCapability(int32_t serial) override;
    ndk::ScopedAStatus getSimSlotsStatus(int32_t serial) override;
    ndk::ScopedAStatus getSimultaneousCallingSupport(int32_t serial) override;
    std::vector<aidlr::config::SimSlotStatus> slots();
    void onEvent(Event e);
};

class RadioModem : public RadioModemBase {
  public:
    ndk::ScopedAStatus getBasebandVersion(int32_t serial) override;
    ndk::ScopedAStatus getImei(int32_t serial) override;
    ndk::ScopedAStatus setRadioPower(int32_t serial, bool powerOn, bool forEmergencyCall,
                                     bool preferredForEmergencyCall) override;
    ndk::ScopedAStatus getModemStackStatus(int32_t serial) override;
    ndk::ScopedAStatus enableModem(int32_t serial, bool on) override;
    ndk::ScopedAStatus sendDeviceState(int32_t serial, aidlr::modem::DeviceStateType type,
                                       bool state) override;
    void onEvent(Event e);

  protected:
    void onResponseFunctionsSet() override;
};

class RadioSim : public RadioSimBase {
  public:
    ndk::ScopedAStatus getIccCardStatus(int32_t serial) override;
    ndk::ScopedAStatus supplyIccPinForApp(int32_t serial, const std::string& pin,
                                          const std::string& aid) override;
    ndk::ScopedAStatus supplyIccPukForApp(int32_t serial, const std::string& puk,
                                          const std::string& pin, const std::string& aid) override;
    ndk::ScopedAStatus getImsiForApp(int32_t serial, const std::string& aid) override;
    ndk::ScopedAStatus iccIoForApp(int32_t serial, const aidlr::sim::IccIo& iccIo) override;
    ndk::ScopedAStatus areUiccApplicationsEnabled(int32_t serial) override;
    ndk::ScopedAStatus setUiccSubscription(int32_t serial,
                                           const aidlr::sim::SelectUiccSub& uiccSub) override;
    ndk::ScopedAStatus getFacilityLockForApp(int32_t serial, const std::string& facility,
                                             const std::string& password, int32_t serviceClass,
                                             const std::string& appId) override;
    ndk::ScopedAStatus reportStkServiceIsRunning(int32_t serial) override;
    ndk::ScopedAStatus sendTerminalResponseToSim(int32_t serial,
                                                 const std::string& contents) override;
    ndk::ScopedAStatus sendEnvelope(int32_t serial, const std::string& contents) override;
    ndk::ScopedAStatus sendEnvelopeWithStatus(int32_t serial,
                                              const std::string& contents) override;
    void onEvent(Event e, const std::vector<uint8_t>& payload = {});

  private:
    void pinRequest(int32_t serial, uint8_t type, const std::string& p1, const std::string& p2,
                    bool puk);
};

class RadioNetwork : public RadioNetworkBase {
  public:
    ndk::ScopedAStatus getVoiceRegistrationState(int32_t serial) override;
    ndk::ScopedAStatus getDataRegistrationState(int32_t serial) override;
    ndk::ScopedAStatus getOperator(int32_t serial) override;
    ndk::ScopedAStatus getSignalStrength(int32_t serial) override;
    ndk::ScopedAStatus getNetworkSelectionMode(int32_t serial) override;
    ndk::ScopedAStatus setNetworkSelectionModeAutomatic(int32_t serial) override;
    ndk::ScopedAStatus getAllowedNetworkTypesBitmap(int32_t serial) override;
    ndk::ScopedAStatus setAllowedNetworkTypesBitmap(int32_t serial, int32_t bitmap) override;
    ndk::ScopedAStatus setIndicationFilter(int32_t serial, int32_t filter) override;
    ndk::ScopedAStatus setSignalStrengthReportingCriteria(
            int32_t serial,
            const std::vector<aidlr::network::SignalThresholdInfo>& infos) override;
    ndk::ScopedAStatus setLinkCapacityReportingCriteria(
            int32_t serial, int32_t hysteresisMs, int32_t hysteresisDlKbps,
            int32_t hysteresisUlKbps, const std::vector<int32_t>& thresholdsDownlinkKbps,
            const std::vector<int32_t>& thresholdsUplinkKbps,
            aidlr::AccessNetwork accessNetwork) override;
    ndk::ScopedAStatus getCellInfoList(int32_t serial) override;
    ndk::ScopedAStatus setCellInfoListRate(int32_t serial, int32_t rate) override;
    ndk::ScopedAStatus getUsageSetting(int32_t serial) override;
    ndk::ScopedAStatus isNrDualConnectivityEnabled(int32_t serial) override;
    void onEvent(Event e);

  private:
    aidlr::network::RegStateResult regState(const RegInfo& r, bool data);
    aidlr::network::SignalStrength signalStrength();
    int32_t mAllowedTypes = 0;
};

class RadioVoice : public RadioVoiceBase {
  public:
    ndk::ScopedAStatus dial(int32_t serial, const aidlr::voice::Dial& dialInfo) override;
    ndk::ScopedAStatus emergencyDial(int32_t serial, const aidlr::voice::Dial& dialInfo,
                                     int32_t categories, const std::vector<std::string>& urns,
                                     aidlr::voice::EmergencyCallRouting routing,
                                     bool hasKnownUserIntentEmergency, bool isTesting) override;
    ndk::ScopedAStatus getCurrentCalls(int32_t serial) override;
    ndk::ScopedAStatus hangup(int32_t serial, int32_t gsmIndex) override;
    ndk::ScopedAStatus hangupWaitingOrBackground(int32_t serial) override;
    ndk::ScopedAStatus hangupForegroundResumeBackground(int32_t serial) override;
    ndk::ScopedAStatus switchWaitingOrHoldingAndActive(int32_t serial) override;
    ndk::ScopedAStatus conference(int32_t serial) override;
    ndk::ScopedAStatus acceptCall(int32_t serial) override;
    ndk::ScopedAStatus rejectCall(int32_t serial) override;
    ndk::ScopedAStatus getLastCallFailCause(int32_t serial) override;
    ndk::ScopedAStatus sendDtmf(int32_t serial, const std::string& s) override;
    ndk::ScopedAStatus startDtmf(int32_t serial, const std::string& s) override;
    ndk::ScopedAStatus stopDtmf(int32_t serial) override;
    ndk::ScopedAStatus setMute(int32_t serial, bool enable) override;
    ndk::ScopedAStatus getMute(int32_t serial) override;
    ndk::ScopedAStatus getClir(int32_t serial) override;
    ndk::ScopedAStatus getTtyMode(int32_t serial) override;
    ndk::ScopedAStatus setTtyMode(int32_t serial, aidlr::voice::TtyMode mode) override;
    ndk::ScopedAStatus isVoNrEnabled(int32_t serial) override;
    ndk::ScopedAStatus getPreferredVoicePrivacy(int32_t serial) override;
    void onEvent(Event e);

  private:
    void manage(int32_t serial, uint8_t op, uint8_t id,
                ndk::ScopedAStatus (aidlr::voice::IRadioVoiceResponse::*resp)(const aidlr::RadioResponseInfo&));
    bool mMute = false;
};

class RadioMessaging : public RadioMessagingBase {
  public:
    ndk::ScopedAStatus sendSms(int32_t serial,
                               const aidlr::messaging::GsmSmsMessage& message) override;
    ndk::ScopedAStatus sendSmsExpectMore(int32_t serial,
                                         const aidlr::messaging::GsmSmsMessage& message) override;
    ndk::ScopedAStatus acknowledgeLastIncomingGsmSms(
            int32_t serial, bool success, aidlr::messaging::SmsAcknowledgeFailCause cause) override;
    ndk::ScopedAStatus getSmscAddress(int32_t serial) override;
    ndk::ScopedAStatus reportSmsMemoryStatus(int32_t serial, bool available) override;
    void onEvent(Event e, const std::vector<uint8_t>& payload);

  private:
    void send(int32_t serial, const aidlr::messaging::GsmSmsMessage& message, bool more);
    uint8_t mLastId = 0;
};

class RadioData : public RadioDataBase {
  public:
    ndk::ScopedAStatus getDataCallList(int32_t serial) override;
    ndk::ScopedAStatus setDataAllowed(int32_t serial, bool allow) override;
    ndk::ScopedAStatus setInitialAttachApn(
            int32_t serial, const std::optional<aidlr::data::DataProfileInfo>& info) override;
    ndk::ScopedAStatus setDataProfile(
            int32_t serial, const std::vector<aidlr::data::DataProfileInfo>& profiles) override;
};

}  // namespace android::hardware::radio::samsung
