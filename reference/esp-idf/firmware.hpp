// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "rr_revision.hpp"
#include "sdkconfig.h"
#include "pairing.hpp"
#include <cstdio>

namespace railruntime {
inline void firmware(pairing::Role role, const char* profile) {
    std::printf("RR VERSION 1 %u %s %s %s %s\n", static_cast<unsigned>(role),
                CONFIG_IDF_TARGET, profile, RR_APP_REV, RR_PROTOCOL_REV);
    std::fflush(stdout);
}
}
