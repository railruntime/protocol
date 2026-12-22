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
    Bench() {
        engine.id.fill('D');
        throttle.id.fill('T');
        Keys keys{};
        keys.fill(0x37);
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
