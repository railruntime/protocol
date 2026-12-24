// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "../cpp/wireless_control.hpp"
#include "../cpp/test_mac.hpp"
#include <cstdlib>

// Host-only fixture with synthetic identities. Never link into firmware.
namespace railruntime::simulation {
using namespace wireless;
using namespace pairing;
using Packet = wireless::Frame;

struct Bench {
    Identity engine{Role::decoder, {}, {2,0,0,0,0,1}};
    Identity throttle{Role::throttle, {}, {2,0,0,0,0,2}};
    Record d{}, t{};
    HostMac dm{}, tm{};
    explicit Bench(unsigned slot = 0, bool gateway = false, std::string_view suffix = {}) {
        if (slot >= 4) std::abort();
        engine.id.fill(static_cast<char>('D' + slot));
        engine.mac.back() = static_cast<std::uint8_t>(1 + 2 * slot);
        throttle.id.fill(gateway ? 'W' : 'T');
        if (gateway) throttle.mac.back() = 10;
        if (!suffix.empty()) {
            if (suffix.size() != 11 || slot != 0) std::abort();
            std::copy(suffix.begin(), suffix.end(), engine.id.begin() + 1);
            std::copy(suffix.begin(), suffix.end(), throttle.id.begin() + 1);
        }
        Keys keys{};
        keys.fill(static_cast<std::uint8_t>((gateway ? 0x57 : 0x37) + slot));
        d = {1, engine, throttle, keys};
        t = {1, throttle, engine, keys};
        dm.keys = tm.keys = keys;
    }

    Packet packet(const Outbound& m, bool from_cab) {
        Packet f{};
        if (!m || !seal(from_cab ? t : d, from_cab ? tm : dm, *m, f)) std::abort();
        return f;
    }
};
}  // namespace railruntime::simulation
