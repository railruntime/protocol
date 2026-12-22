// SPDX-License-Identifier: GPL-3.0-only
// Host-only. No network or physical outputs. stdin is driven by the bench launcher.
#include "link.hpp"
#include "bench_report.hpp"
#include <chrono>
#include <iostream>
#include <string>

using namespace railruntime::wireless;

int main() {
    using Link = railruntime::simulation::Link;
    Link radio;
    Reporter reporter;
    const auto start = std::chrono::steady_clock::now();
    Tick next = 0;
    std::string line;
    while (std::getline(std::cin, line)) {
        const auto now = static_cast<Tick>(std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - start).count());
        radio.advance(now);
        if (line.rfind("link ", 0) == 0) {
            const auto mode = line.substr(5);
            if (mode == "on") radio.loss = Link::Loss::none;
            else if (mode == "off") radio.loss = Link::Loss::all;
            else if (mode == "commands") radio.loss = Link::Loss::commands;
            else if (mode == "replies") radio.loss = Link::Loss::replies;
            else if (mode == "telemetry") radio.loss = Link::Loss::telemetry;
            else continue;
            std::printf("RR LINK %s\n", mode.c_str());
        }
        if (line.rfind("decoder ", 0) == 0) radio.local(line.substr(8), now);
        if (line.rfind("cab ", 0) == 0) radio.send(line.substr(4), now);
        if (now >= next) {
            radio.notify(radio.decoder.sample(now), now);
            next = now + sample_interval;
        }
        reporter.update(radio.cab, now);
        report(radio.decoder);
        report(radio.cab);
        std::fflush(stdout);
    }
}
