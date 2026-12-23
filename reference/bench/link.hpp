// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "fixture.hpp"
#include "../cpp/bench_report.hpp"

namespace railruntime::simulation {

// Host-only radio path. Console inputs and endpoint clocks stay independent.
struct Link {
    Bench bench;
    SimulatedDecoder decoder;
    Cab cab;
    Diagnostics engineStats{}, cabStats{};
    explicit Link(std::uint32_t epoch = 1, unsigned slot = 0) : bench(slot), decoder(bench.d, epoch), cab(bench.t, epoch) {}
    enum class Loss { none, all, commands, replies, telemetry };
    Loss loss = Loss::none;

    void advance(Tick now) {
        engineStats.advance(decoder, now);
        cab.advance(now);
    }

    void notify(const Outbound& m, Tick now) {
        if (!m) return;
        ++engineStats.tx;
        engineStats.reply(m);
        if (loss == Loss::all ||
            (loss == Loss::replies && std::holds_alternative<wire::Reply>(m->body)) ||
            (loss == Loss::telemetry && std::holds_alternative<wire::Telemetry>(m->body))) {
            ++engineStats.dropped;
            return;
        }
        ++cabStats.rx;
        cab.receive(bench.t, bench.tm, bench.engine.mac, bench.packet(m, false), now);
    }

    void local(std::string_view line, Tick now) {
        notify(decoder.input(line, now), now);
    }

    void deliver(const Packet& packet, Tick now) {
        ++cabStats.tx;
        if (loss == Loss::all || loss == Loss::commands) {
            ++cabStats.dropped;
            return;
        }
        ++engineStats.rx;
        notify(decoder.receive(bench.d, bench.dm, bench.throttle.mac, packet, now), now);
    }

    void press(throttle::Inputs event, Tick now, unsigned step = 25) {
        if (auto m = cab.press(event, now, step, decoder.limit())) deliver(bench.packet(m, true), now);
    }

    void send(std::string_view line, Tick now) {
        auto m = cab.input(line, now);
        if (m) deliver(bench.packet(m, true), now);
    }
};
}  // namespace railruntime::simulation
