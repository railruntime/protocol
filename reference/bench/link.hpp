// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "fixture.hpp"
#include "../cpp/bench_report.hpp"

namespace railruntime::simulation {

// Host-only radio path. Console inputs and endpoint clocks stay independent.
struct Link {
    Bench bench, gateway;
    const Tick boot;
    bool web{};
    SimulatedDecoder decoder;
    Cab cab, browser;
    Cab& activeCab() { return web ? browser : cab; }
    const Cab& activeCab() const { return web ? browser : cab; }
    Bench& endpoint() { return web ? gateway : bench; }
    void route(bool toWeb) {
        web = toWeb;
        decoder.routeTo(endpoint().d);
    }
    void emergency(bool fromWeb, Tick now) {
        route(fromWeb);
        if (auto m = activeCab().stopAtBoot(boot, now)) deliver(endpoint().packet(m, true), now);
    }
    Diagnostics engineStats{}, cabStats{};
    explicit Link(std::uint32_t epoch = 1, unsigned slot = 0, std::string_view suffix = {})
        : bench(slot, false, suffix), gateway(slot, true, suffix),
        boot(epoch), decoder(bench.d, epoch), cab(bench.t, epoch), browser(gateway.t, epoch) {}
    enum class Loss { none, all, commands, replies, telemetry };
    Loss loss = Loss::none;

    void advance(Tick now) {
        engineStats.advance(decoder, now);
        cab.advance(now);
        browser.advance(now);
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
        auto& peer = endpoint();
        activeCab().receive(peer.t, peer.tm, peer.engine.mac, peer.packet(m, false), now);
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
        auto& peer = endpoint();
        notify(decoder.receive(peer.d, peer.dm, peer.throttle.mac, packet, now), now);
    }

    void press(throttle::Inputs event, Tick now, unsigned step = 25) {
        if (auto m = activeCab().press(event, now, step, decoder.limit())) deliver(endpoint().packet(m, true), now);
    }

    void send(std::string_view line, Tick now) {
        auto m = activeCab().input(line, now);
        if (m) deliver(endpoint().packet(m, true), now);
    }
};
}  // namespace railruntime::simulation
