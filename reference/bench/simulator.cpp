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
    std::optional<Link> endpoints;
    std::uint32_t epoch = 0;
    Reporter reporter;
    const auto start = std::chrono::steady_clock::now();
    Tick next = 0;
    std::string line;
    while (std::getline(std::cin, line)) {
        const auto now = static_cast<Tick>(std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - start).count());
        if (!epoch || line == "bench restart" || line == "bench storage") {
            const char* cause = !epoch ? "start" : "restart";
            std::printf("RR BOOT decoder %s\nRR BOOT cab %s\n", cause, cause);
            endpoints.reset();
            reporter = Reporter{};
            next = now;
            std::puts("RR LINK on");
            if (epoch == UINT32_MAX || line == "bench storage") {
                std::puts("RR STORAGE_ERROR");
            } else {
                endpoints.emplace(++epoch);
            }
        }
        if (!endpoints) {
            std::fflush(stdout);
            continue;
        }
        auto& radio = *endpoints;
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
        radio.engineStats.report("decoder");
        radio.cabStats.report("cab");
        std::fflush(stdout);
    }
}
