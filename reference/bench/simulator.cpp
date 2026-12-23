// SPDX-License-Identifier: GPL-3.0-only
// Host-only. No network or physical outputs. stdin is driven by the bench launcher.
#include "ownership.hpp"
#include <sstream>
#include "bench_report.hpp"
#include <chrono>
#include <iostream>
#include <string>

using namespace railruntime::wireless;

int main() {
    using Link = railruntime::simulation::Link;
    std::optional<Link> endpoints;
    std::uint32_t epoch = 0;
    std::optional<railruntime::control::FunctionProfile> installed;
    auto installed_routes = railruntime::control::identity;
    railruntime::control::Effects installed_effects{};
    Reporter reporter;
    railruntime::simulation::Ownership control;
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
            control.menu.step = 25;
            control.reset();
            reporter = Reporter{};
            next = now;
            std::puts("RR LINK on");
            if (epoch == UINT32_MAX || line == "bench storage") {
                std::puts("RR STORAGE_ERROR");
            } else {
                endpoints.emplace(++epoch);
                if (installed) endpoints->decoder.configure(*installed, installed_routes, installed_effects);
            }
        }
        if (!endpoints) {
            std::fflush(stdout);
            continue;
        }
        auto& radio = *endpoints;
        const auto previous = radio.engineStats.rx;
        radio.advance(now);
        control.reconcile(radio);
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
        if (line.rfind("effect-profile ", 0) == 0) {
            std::istringstream input(line.substr(15));
            Tick version{};
            std::string id;
            railruntime::control::FunctionProfile profile{};
            input >> version >> id;
            for (auto& slot : profile) input >> slot;
            railruntime::control::OutputMap routes{};
            for (auto& channel : routes) input >> channel;
            railruntime::control::Effects effects{};
            for (auto& e : effects) input >> e.mode >> e.brightness >> e.interval >> e.partner;
            if (input && version == control.revision &&
                radio.cab.display() != Display::uncertain && radio.decoder.configure(profile, routes, effects)) {
                installed = profile;
                installed_routes = routes;
                installed_effects = effects;
                ++control.revision;
                std::printf("RR PROFILE %s\n", id.c_str());
                next = now;
            }
        } else if (line == "decoder offer" || line == "decoder web") {
            control.offer(radio, line == "decoder web" ? "web" : "handheld", now);
        } else if (line.rfind("decoder ", 0) == 0) {
            radio.local(line.substr(8), now);
            if (line != "decoder clear") control.reset();
        } else if (line.rfind("cab menu ", 0) == 0) {
            std::istringstream input(line.substr(9));
            Tick version{}, screen{};
            std::string key;
            int delta{};
            if (input >> version >> screen >> key >> delta)
                control.navigate(radio, version, screen, key, delta,
                    installed.value_or(railruntime::control::FunctionProfile{0, 0, 1000}), now);
        } else if (line.rfind("cab turn ", 0) == 0) {
            std::istringstream input(line.substr(9));
            Tick version{};
            int detents{};
            char direction{};
            if (input >> version >> direction >> detents && (direction == 'F' || direction == 'R'))
                control.turn(radio, version, detents, direction == 'R', now);
        } else if (line.rfind("cab ", 0) == 0) {
            control.command(radio, "handheld", line.substr(4), now);
        } else if (line.rfind("web ", 0) == 0) {
            std::istringstream input(line.substr(4));
            Tick version{};
            std::string actor, command;
            if (input >> version >> actor && std::getline(input >> std::ws, command) &&
                (version == control.revision || command == "stop"))
                control.command(radio, actor, command, now);
        }
        if (now >= next || radio.engineStats.rx != previous || line.rfind("decoder ", 0) == 0) {
            radio.notify(radio.decoder.sample(now), now);
            next = now + sample_interval;
        }
        reporter.update(radio.cab, now, &radio.decoder);
        report(radio.decoder);
        report(radio.cab);
        std::printf("RR CONTROL %llu %s %s %s %d\n",
                    static_cast<unsigned long long>(control.revision), control.owner.c_str(),
                    control.offered.c_str(), state(radio.cab.display()), radio.cab.acknowledged());
        std::printf("RR MENU %llu %d %d %u\n", static_cast<unsigned long long>(control.menu.revision),
                    static_cast<int>(control.menu.page), control.menu.cursor, control.menu.step);
        radio.engineStats.report("decoder");
        radio.cabStats.report("cab");
        std::fflush(stdout);
    }
}
