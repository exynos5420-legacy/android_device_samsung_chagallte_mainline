/*
 * SPDX-FileCopyrightText: 2026 The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 *
 * RFS channel of the SIPC5 link: the modem reads and writes its NV data
 * (/efs/nv_data.bin) through the AP.
 */

#pragma once

#include <string>

#include "ipc/SipcLink.h"

namespace android::hardware::radio::samsung::modem {

class RfsServer {
  public:
    static void attach(ipc::SipcLink* link, const std::string& nvPath);
};

}  // namespace android::hardware::radio::samsung::modem
