// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "control.hpp"

namespace railruntime::simulation {

// Exercise both codec directions in memory. No transmission or authentication.
inline control::Outbound loopback(const control::Outbound& message) noexcept {
    if (!message) return {};
    std::uint8_t bytes[wire::max_size]{};
    const auto size = wire::encode(*message, bytes, sizeof bytes);
    wire::Message received{};
    if (!size || !wire::decode(bytes, size, received)) return {};
    return received;
}

}  // namespace railruntime::simulation
