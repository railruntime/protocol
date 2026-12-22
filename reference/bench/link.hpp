// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "fixture.hpp"

namespace railruntime::simulation {

// Host-only radio path. Console inputs and endpoint clocks stay independent.
struct Link {
    Bench bench;
    SimulatedDecoder decoder{bench.d, 1};
    Cab cab{bench.t, 1};
    enum class Loss { none, all, commands, replies, telemetry };
    Loss loss = Loss::none;

    void advance(Tick now) {
        decoder.advance(now);
        cab.advance(now);
    }

    void notify(const Outbound& m, Tick now) {
        if (!m || loss == Loss::all) return;
        if (loss == Loss::replies && std::holds_alternative<wire::Reply>(m->body)) return;
        if (loss == Loss::telemetry && std::holds_alternative<wire::Telemetry>(m->body)) return;
        cab.receive(bench.t, bench.tm, bench.engine.mac, bench.packet(m, false), now);
    }

    void local(std::string_view line, Tick now) {
        notify(decoder.input(line, now), now);
    }

    void deliver(const Packet& packet, Tick now) {
        if (loss == Loss::all || loss == Loss::commands) return;
        notify(decoder.receive(bench.d, bench.dm, bench.throttle.mac, packet, now), now);
    }

    void send(std::string_view line, Tick now) {
        auto m = cab.input(line, now);
        if (m) deliver(bench.packet(m, true), now);
    }
};
}  // namespace railruntime::simulation
