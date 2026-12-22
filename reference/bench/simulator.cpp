// SPDX-License-Identifier: GPL-3.0-only
// Host-only. No network or physical outputs. stdin is driven by the bench launcher.
#include "fixture.hpp"
#include "bench_report.hpp"
#include <chrono>
#include <iostream>
#include <string>

using namespace railruntime::wireless;

int main() {
    railruntime::simulation::Bench bench;
    SimulatedDecoder decoder(bench.d, 1);
    Cab cab(bench.t, 1);
    Reporter reporter;
    const auto start = std::chrono::steady_clock::now();
    Tick next = 0;
    bool online = true;
    std::string line;
    while (std::getline(std::cin, line)) {
        const auto now = static_cast<Tick>(std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - start).count());
        decoder.advance(now);
        cab.advance(now);
        if (line == "link off" || line == "link on") {
            online = line == "link on";
            std::puts(online ? "RR LINK on" : "RR LINK off");
        }
        const auto notify = [&](const Outbound& m) {
            if (online && m)
                cab.receive(bench.t, bench.tm, bench.engine.mac, bench.packet(m, false), now);
        };
        if (line.rfind("decoder ", 0) == 0) notify(decoder.input(line.substr(8), now));
        if (line.rfind("cab ", 0) == 0) {
            auto m = cab.input(line.substr(4), now);
            if (online && m)
                notify(decoder.receive(bench.d, bench.dm, bench.throttle.mac,
                                       bench.packet(m, true), now));
        }
        if (now >= next) {
            notify(decoder.sample(now));
            next = now + sample_interval;
        }
        reporter.update(cab, now);
        report(decoder);
        report(cab);
        std::fflush(stdout);
    }
}
