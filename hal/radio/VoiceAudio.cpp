/*
 * SPDX-FileCopyrightText: 2026 The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#define LOG_TAG "samsung-ipc-voice"

#include "VoiceAudio.h"

#include <android-base/file.h>
#include <android-base/logging.h>
#include <android-base/parseint.h>
#include <android-base/strings.h>

#include <tinyalsa/asoundlib.h>

namespace android::hardware::radio::samsung {

using ::android::base::Split;
using ::android::base::Trim;

// Format:
//   pcm = <card>,<device>
//   [section]          common | off | speaker | headset | headphone | handset | bluetooth
//   <control name> = <value>[,<value>...]
bool VoiceAudio::load(const std::string& path) {
    std::string text;
    if (!::android::base::ReadFileToString(path, &text)) {
        LOG(WARNING) << "No voice audio config " << path;
        return false;
    }
    std::string section = "global";
    for (auto line : Split(text, "\n")) {
        line = Trim(line);
        if (line.empty() || line[0] == '#') continue;
        if (line.front() == '[' && line.back() == ']') {
            section = Trim(line.substr(1, line.size() - 2));
            continue;
        }
        auto eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string key = Trim(line.substr(0, eq)), value = Trim(line.substr(eq + 1));
        if (section == "global" && key == "pcm") {
            auto p = Split(value, ",");
            if (p.size() == 2) {
                ::android::base::ParseInt(Trim(p[0]), &mCard);
                ::android::base::ParseInt(Trim(p[1]), &mDevice);
            }
            continue;
        }
        mSections[section].emplace_back(key, value);
    }
    LOG(INFO) << "Voice audio: pcm " << mCard << "," << mDevice << ", " << mSections.size()
              << " sections";
    return true;
}

void VoiceAudio::apply(const std::string& section) {
    auto it = mSections.find(section);
    if (it == mSections.end()) return;
    struct mixer* mixer = mixer_open(mCard);
    if (!mixer) {
        LOG(ERROR) << "mixer_open " << mCard;
        return;
    }
    for (auto& [name, value] : it->second) {
        struct mixer_ctl* ctl = mixer_get_ctl_by_name(mixer, name.c_str());
        if (!ctl) {
            LOG(WARNING) << "No mixer control '" << name << "'";
            continue;
        }
        int ret = 0;
        if (mixer_ctl_get_type(ctl) == MIXER_CTL_TYPE_ENUM) {
            ret = mixer_ctl_set_enum_by_string(ctl, value.c_str());
        } else {
            auto values = Split(value, ",");
            for (unsigned i = 0; i < mixer_ctl_get_num_values(ctl); i++) {
                int v = 0;
                const std::string& s = Trim(values[std::min<size_t>(i, values.size() - 1)]);
                if (s == "on" || s == "On") v = 1;
                else if (s == "off" || s == "Off") v = 0;
                else ::android::base::ParseInt(s, &v);
                ret |= mixer_ctl_set_value(ctl, i, v);
            }
        }
        if (ret) LOG(WARNING) << "Setting '" << name << "' = " << value << " failed";
    }
    mixer_close(mixer);
}

void VoiceAudio::openPcm(bool wideband) {
    struct pcm_config cfg = {};
    cfg.channels = 2;
    cfg.rate = wideband ? 16000 : 8000;
    cfg.period_size = 160;
    cfg.period_count = 2;
    cfg.format = PCM_FORMAT_S16_LE;
    mOut = pcm_open(mCard, mDevice, PCM_OUT, &cfg);
    if (!mOut || !pcm_is_ready(mOut)) {
        LOG(ERROR) << "voice playback PCM: " << (mOut ? pcm_get_error(mOut) : "open failed");
    } else if (pcm_start(mOut)) {
        LOG(ERROR) << "voice playback start: " << pcm_get_error(mOut);
    }
    mIn = pcm_open(mCard, mDevice, PCM_IN, &cfg);
    if (!mIn || !pcm_is_ready(mIn)) {
        LOG(ERROR) << "voice capture PCM: " << (mIn ? pcm_get_error(mIn) : "open failed");
    } else if (pcm_start(mIn)) {
        LOG(ERROR) << "voice capture start: " << pcm_get_error(mIn);
    }
}

void VoiceAudio::closePcm() {
    if (mOut) pcm_close(mOut);
    if (mIn) pcm_close(mIn);
    mOut = mIn = nullptr;
}

void VoiceAudio::update(bool callActive, const std::string& route, bool wideband) {
    std::string r = route.empty() || route == "none" ? "handset" : route;
    if (!callActive) {
        if (!mActive) return;
        closePcm();
        apply("off");
        mActive = false;
        mRoute.clear();
        LOG(INFO) << "Voice path off";
        return;
    }
    if (!mActive) {
        apply("common");
        openPcm(wideband);
        mActive = true;
    }
    if (r != mRoute) {
        apply(r);
        mRoute = r;
        LOG(INFO) << "Voice path: " << r;
    }
}

}  // namespace android::hardware::radio::samsung
