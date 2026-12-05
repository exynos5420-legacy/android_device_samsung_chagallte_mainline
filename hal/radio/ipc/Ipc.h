/*
 * SPDX-FileCopyrightText: 2026 The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 *
 * Samsung IPC 4.1 (FMT channel) as spoken by the XMM7160 firmware of the
 * SM-T805. Message numbers and layouts were taken from the stock
 * libsec-ril.so (IpcProtocol41) and match libsamsung-ipc where both exist.
 */

#pragma once

#include <cstdint>

namespace android::hardware::radio::samsung::ipc {

// Frame: header followed by data. One read()/write() on /dev/umts_ipc0 is one frame.
struct __attribute__((packed)) Header {
    uint16_t length;  // header + data
    uint8_t mseq;     // our sequence number
    uint8_t aseq;     // in responses: the request's mseq
    uint8_t group;
    uint8_t index;
    uint8_t type;
};
static_assert(sizeof(Header) == 7);

constexpr uint16_t cmd(uint8_t group, uint8_t index) {
    return group << 8 | index;
}

// Request types
enum : uint8_t { EXEC = 1, GET = 2, SET = 3, CFRM = 4, EVENT = 5 };
// Response types
enum : uint8_t { INDI = 1, RESP = 2, NOTI = 3 };

enum : uint16_t {
    PWR_PHONE_PWR_UP = 0x0101,
    PWR_PHONE_PWR_OFF = 0x0102,
    PWR_PHONE_RESET = 0x0103,
    PWR_PHONE_STATE = 0x0107,

    CALL_OUTGOING = 0x0201,
    CALL_INCOMING = 0x0202,
    CALL_RELEASE = 0x0203,
    CALL_ANSWER = 0x0204,
    CALL_STATUS = 0x0205,
    CALL_LIST = 0x0206,
    CALL_BURST_DTMF = 0x0207,
    CALL_CONT_DTMF = 0x0208,
    CALL_WAITING = 0x0209,
    CALL_LINE_ID = 0x020a,
    CALL_HOLD = 0x0213,

    SMS_SEND_MSG = 0x0401,
    SMS_INCOMING_MSG = 0x0402,
    SMS_DELIVER_REPORT = 0x0406,
    SMS_DEVICE_READY = 0x0407,
    SMS_SVC_CENTER_ADDR = 0x040a,
    SMS_MEM_STATUS = 0x040c,

    SEC_PIN_STATUS = 0x0501,
    SEC_PHONE_LOCK = 0x0502,
    SEC_RSIM_ACCESS = 0x0505,
    SEC_SIM_ICC_TYPE = 0x0507,
    SEC_LOCK_INFO = 0x0508,
    SEC_ICCID = 0x050c,
    SEC_SIMAPPS_INFO = 0x050f,

    SAT_ENVELOPE_CMD = 0x0e02,
    SAT_PROACTIVE_CMD = 0x0e03,
    SAT_SETUP_EVENT_LIST = 0x0e09,

    DISP_ICON_INFO = 0x0701,
    DISP_RSSI_INFO = 0x0706,

    NET_PLMN_SEL = 0x0802,
    NET_SERVING_NETWORK = 0x0803,
    NET_PLMN_LIST = 0x0804,
    NET_REGIST = 0x0805,
    NET_MODE_SEL = 0x080a,

    SND_SPKR_VOLUME_CTRL = 0x0901,
    SND_MIC_MUTE_CTRL = 0x0902,
    SND_AUDIO_PATH_CTRL = 0x0903,
    SND_RINGBACK_TONE = 0x0908,
    SND_CLOCK_CTRL = 0x0909,
    SND_WB_AMR_REPORT = 0x090a,

    MISC_ME_VERSION = 0x0a01,
    MISC_ME_IMSI = 0x0a02,
    MISC_ME_SN = 0x0a03,
    MISC_TIME_INFO = 0x0a05,

    SS_MANAGE_CALL = 0x0c07,

    GPRS_DEFINE_PDP_CONTEXT = 0x0d01,
    GPRS_PS = 0x0d03,
    GPRS_PDP_CONTEXT = 0x0d04,
    GPRS_IP_CONFIGURATION = 0x0d09,
    GPRS_CALL_STATUS = 0x0d10,

    GEN_PHONE_RES = 0x8001,
};

// PWR_PHONE_STATE request data
constexpr uint8_t PHONE_STATE_LPM[] = {0x01, 0x00};
constexpr uint8_t PHONE_STATE_NORMAL[] = {0x02, 0x02};

// SEC_PIN_STATUS (response/notification data[0])
enum : uint8_t {
    PIN_READY = 0x00,
    PIN_SIM_LOCK_REQUIRED = 0x01,
    PIN_INSIDE_PF_ERROR = 0x02,
    PIN_LOCK_SC = 0x03,
    PIN_LOCK_FD = 0x04,
    PIN_LOCK_PN = 0x05,
    PIN_LOCK_PU = 0x06,
    PIN_LOCK_PP = 0x07,
    PIN_LOCK_PC = 0x08,
    PIN_CARD_NOT_PRESENT = 0x80,
    PIN_CARD_ERROR = 0x81,
    PIN_INIT_COMPLETE = 0x82,
    PIN_PB_INIT_COMPLETE = 0x83,
};
// data[1] for PIN_LOCK_SC
enum : uint8_t { LOCK_SC_PIN1_REQ = 0x01, LOCK_SC_PUK_REQ = 0x02, LOCK_SC_CARD_BLOCKED = 0x05 };
// SEC_PIN_STATUS SET type
enum : uint8_t { PIN_TYPE_PIN1 = 0x03, PIN_TYPE_PIN2 = 0x09 };

// SEC_RSIM_ACCESS commands (3GPP TS 27.007 +CRSM)
enum : uint8_t { RSIM_READ_BINARY = 0xb0, RSIM_READ_RECORD = 0xb2, RSIM_GET_RESPONSE = 0xc0,
                 RSIM_UPDATE_BINARY = 0xd6, RSIM_UPDATE_RECORD = 0xdc, RSIM_STATUS = 0xf2 };

// CALL_LIST entry status (state = status - 1 is the AIDL CallState)
enum : uint8_t { CALL_ACTIVE = 1, CALL_HOLDING, CALL_DIALING, CALL_ALERTING, CALL_INCOMING_ST,
                 CALL_WAITING_ST };
// Call types (u16, high byte)
constexpr uint16_t CALL_TYPE_VOICE = 0x0100;
// Number prefix (TON/NPI)
enum : uint8_t { PREFIX_INTL = 0x11, PREFIX_UNKNOWN = 0x21 };

// SND_AUDIO_PATH_CTRL path (data[0])
enum : uint8_t { PATH_HANDSET = 0x01, PATH_HEADSET = 0x02, PATH_HFK = 0x03, PATH_BLUETOOTH = 0x04,
                 PATH_STEREO_BT = 0x05, PATH_SPEAKER = 0x06, PATH_HEADPHONE = 0x07,
                 PATH_BT_NO_NR = 0x08 };
// SND_SPKR_VOLUME_CTRL type (data[0])
enum : uint8_t { VOLUME_VOICE = 0x01, VOLUME_SPEAKER = 0x11, VOLUME_HEADSET = 0x31,
                 VOLUME_BTVOICE = 0x41 };

// SS_MANAGE_CALL (data[0], 3GPP 22.030 CHLD semantics)
enum : uint8_t { MANAGE_RELEASE_ALL_HELD = 1, MANAGE_RELEASE_ACTIVE_ACCEPT_HELD = 2,
                 MANAGE_RELEASE_SPECIFIC = 3, MANAGE_HOLD_ACTIVE_ACCEPT_HELD = 4,
                 MANAGE_HOLD_ALL_EXCEPT = 5, MANAGE_CONFERENCE = 6, MANAGE_ECT = 7 };

// NET_REGIST / SERVING_NETWORK registration status (libsec-ril FUN_001ced7c)
enum : uint8_t { REG_NONE = 1, REG_HOME = 2, REG_SEARCHING = 3, REG_DENIED = 4, REG_UNKNOWN = 5,
                 REG_ROAMING = 6, REG_NONE_EMERGENCY = 8 };
// NET act (access technology), per the libsec-ril act table
enum : uint8_t { ACT_GSM = 0x01, ACT_GPRS = 0x02, ACT_EDGE = 0x03, ACT_UMTS = 0x04,
                 ACT_UMTS2 = 0x05, ACT_HSDPA = 0x11, ACT_HSUPA = 0x12, ACT_HSPA = 0x13,
                 ACT_HSPA2 = 0x14, ACT_HSPA3 = 0x15, ACT_HSPAP = 0x16, ACT_HSPAP2 = 0x17,
                 ACT_HSPAP3 = 0x18, ACT_LTE = 0x21, ACT_LTE_CA = 0x30 };
// NET_REGIST GET data: {act, domain}
enum : uint8_t { DOMAIN_CS = 2, DOMAIN_PS = 3 };

}  // namespace android::hardware::radio::samsung::ipc
