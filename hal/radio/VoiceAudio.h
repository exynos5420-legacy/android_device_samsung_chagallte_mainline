/*
 * SPDX-FileCopyrightText: 2026 The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 *
 * Codec side of a voice call: the modem's PCM is wired to the codec (WM5102
 * AIF2). While a call is up the mixer paths of /vendor/etc/voice_paths.conf
 * are applied for the current route and the voice PCM is kept running
 * (hostless) so the codec keeps the path powered.
 */

#pragma once

#include <map>
#include <string>
#include <vector>

struct pcm;

namespace android::hardware::radio::samsung {

class VoiceAudio {
  public:
    bool load(const std::string& path);
    // route: "speaker", "headset", "headphone", "handset", "bluetooth"; "" ends the call path
    void update(bool callActive, const std::string& route, bool wideband);

  private:
    void apply(const std::string& section);
    void openPcm(bool wideband);
    void closePcm();

    std::map<std::string, std::vector<std::pair<std::string, std::string>>> mSections;
    int mCard = 0, mDevice = 1;
    bool mActive = false;
    std::string mRoute;
    struct pcm* mOut = nullptr;
    struct pcm* mIn = nullptr;
};

}  // namespace android::hardware::radio::samsung
