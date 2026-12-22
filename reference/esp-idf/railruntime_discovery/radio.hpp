// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "discovery.hpp"

namespace railruntime::discovery {
// Run once from app_main. Owns the station and ESP-NOW for this diagnostic.
void run(Role local, const char* id, const char* expected);
}
