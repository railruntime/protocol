// SPDX-License-Identifier: GPL-3.0-only
// Host-only. No network or physical outputs. stdin is driven by the bench launcher.
#include "consist.hpp"
#include <sstream>
#include "bench_report.hpp"
#include <chrono>
#include <iostream>
#include <string>

using namespace railruntime::wireless;

struct Settings {
    railruntime::control::FunctionProfile profile{};
    railruntime::control::OutputMap routes{};
    railruntime::control::Effects effects{};

    railruntime::simulation::Performance performance{};
    railruntime::simulation::Mount mount{};

    bool read(std::istream& input) {
        for (auto& slot : profile) input >> slot;
        for (auto& channel : routes) input >> channel;
        for (auto& e : effects) input >> e.mode >> e.brightness >> e.interval >> e.partner;
        input >> performance.maximum >> performance.acceleration >> performance.braking >>
                performance.momentum >> mount.grouped >> mount.reversed >> mount.trim;
        for (auto& point : performance.curve) input >> point;
        input >> performance.minimum >> performance.forward >> performance.reverse;
        return input && performance.valid() && mount.trim >= -20 && mount.trim <= 20;
    }
    bool sameMotion(const Settings& other) const {
        const auto& a = performance;
        const auto& b = other.performance;
        return a.maximum == b.maximum && a.acceleration == b.acceleration &&
               a.braking == b.braking && a.momentum == b.momentum && a.curve == b.curve &&
               a.minimum == b.minimum && a.forward == b.forward && a.reverse == b.reverse;
    }
    bool apply(SimulatedDecoder& decoder) const {
        return decoder.performance(performance) && decoder.configure(profile, routes, effects);
    }
};

#include "commission.hpp"

int main(int argc, char** argv) {
    if (argc == 4 && std::string_view(argv[1]) == "--commission") {
        Settings settings;
        std::istringstream input(argv[3]);
        if (!settings.read(input) || argv[2][0] < '0' || argv[2][0] > '3' || argv[2][1]) return 2;
        return commission(settings, argv[2][0] - '0');
    }
    using railruntime::simulation::Link;
    railruntime::simulation::Fleet fleet;
    if (argc >= 2 && argv[1][0] >= '1' && argv[1][0] <= '4' && !argv[1][1])
        fleet.count = argv[1][0] - '0';
    bool ready = false;
    std::uint32_t epoch = 0;
    std::array<std::optional<Settings>, 4> installed;
    std::string_view suffix;
    if (argc == 3 && std::string_view(argv[1]) == "--peers") {
        suffix = argv[2];
        if (suffix.size() != 11 || suffix.find_first_not_of("0123456789abcdef") != std::string_view::npos)
            return 1;
    } else if (argc > 2) {
        if (static_cast<unsigned>(argc) != fleet.count + 2) return 1;
        for (unsigned i = 0; i < fleet.count; ++i) {
            std::istringstream input(argv[i + 2]);
            if (!installed[i].emplace().read(input)) return 1;
        }
    }
    Reporter reporter;
    railruntime::simulation::Ownership control;
    railruntime::simulation::Consist train{fleet, control};
    const bool grouped = fleet.count > 1 && installed[0] && installed[0]->mount.grouped;
    const bool fleetMode = fleet.count > 1 || installed[0].has_value();
    const auto start = std::chrono::steady_clock::now();
    Tick next = 0;
    std::string line;
    while (std::getline(std::cin, line)) {
        const auto now = static_cast<Tick>(std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - start).count());
        if (fleetMode && line != "tick") {
            std::istringstream input(line);
            Tick generation{};
            if (!(input >> generation) || generation != fleet.generation ||
                !std::getline(input >> std::ws, line)) continue;
        }
        if (!epoch || line == "bench restart" || line == "bench storage") {
            const char* cause = !epoch ? "start" : "restart";
            std::printf("RR BOOT decoder %s\nRR BOOT cab %s\n", cause, cause);
            ready = false;
            control.menu.step = 25;
            control.reset();
            train.target = 0;
            reporter = Reporter{};
            next = now;
            std::puts("RR LINK on");
            if (epoch == UINT32_MAX || line == "bench storage") {
                std::puts("RR STORAGE_ERROR");
            } else {
                fleet.restart(++epoch, suffix);
                ready = true;
                for (unsigned i = 0; i < fleet.count; ++i)
                    if (installed[i] && !installed[i]->apply(fleet.links[i]->decoder)) return 1;
            }
        }
        if (!ready) {
            std::fflush(stdout);
            continue;
        }
        for (unsigned i = 0; i < fleet.count; ++i) fleet.links[i]->advance(now);
        auto& radio = fleet.current();
        const auto previous = radio.engineStats.rx;

        if (grouped) {
            for (unsigned i = 0; i < fleet.count; ++i) train.mounts[i] = installed[i]->mount;
            train.supervise(now);
        } else control.reconcile(radio, now);
        if (line.rfind("link ", 0) == 0) {
            auto mode = line.substr(5);
            unsigned index = fleet.selected;
            if (grouped && mode.size() > 2 && mode[0] >= '0' && mode[0] <= '3' && mode[1] == ' ') {
                index = static_cast<unsigned>(mode[0] - '0');
                if (index >= fleet.count) continue;
                mode.erase(0, 2);
            }
            auto& endpoint = *fleet.links[index];
            if (mode == "on") endpoint.loss = Link::Loss::none;
            else if (mode == "off") endpoint.loss = Link::Loss::all;
            else if (mode == "commands") endpoint.loss = Link::Loss::commands;
            else if (mode == "replies") endpoint.loss = Link::Loss::replies;
            else if (mode == "telemetry") endpoint.loss = Link::Loss::telemetry;
            else continue;
            if (!index) std::printf("RR LINK %s\n", mode.c_str());
        }
        bool refreshed = false;
        if (fleetMode && line.rfind("refresh ", 0) == 0) {
            // Validate a complete replacement on isolated decoders. Never touch an active
            // session, an outstanding offer, or a decoder with an unresolved fault.
            std::istringstream input(line.substr(8));
            Tick version{};
            auto updates = installed;
            bool valid = (input >> version) && version == control.revision &&
                control.owner == "none" && control.offered == "none" && !fleet.local_stop_required;
            for (unsigned i = 0; valid && i < fleet.count; ++i) {
                const auto& link = *fleet.links[i];
                SimulatedDecoder probe(link.bench.d, epoch);
                valid = link.decoder.inhibited() && !link.decoder.motor() && !link.decoder.tripped() &&
                    link.cab.display() != Display::uncertain && !link.cab.offered() &&
                    updates[i].emplace().read(input) && updates[i]->mount.grouped == grouped && updates[i]->apply(probe);
            }
            if (valid) {
                for (unsigned i = 0; i < fleet.count; ++i)
                    if (!updates[i]->apply(fleet.links[i]->decoder)) return 1;
                installed = updates;
                for (unsigned i = 0; i < fleet.count; ++i) train.mounts[i] = installed[i]->mount;
                refreshed = true;
                ++fleet.generation;
                ++control.revision;
                reporter = Reporter{};
                next = now;
            } else {
                std::puts("RR DEFER");
            }
        } else if (grouped) {
            train.handle(line, installed[0]->profile, now);
        } else if (line.rfind("effect-profile ", 0) == 0) {
            std::istringstream input(line.substr(15));
            Tick version{};
            std::string id;
            Settings settings;
            // Validate the whole snapshot before mutating either part. Motion
            // changes require inhibition. Function edits can also apply at rest.
            SimulatedDecoder probe(radio.bench.d, epoch);
            const auto& prior = installed[fleet.selected];
            if (input >> version >> id && settings.read(input) && version == control.revision &&
                !radio.decoder.motor() && !radio.decoder.tripped() && settings.apply(probe) &&
                radio.activeCab().display() != Display::uncertain &&
                (radio.decoder.inhibited() ? settings.apply(radio.decoder) :
                 prior && prior->sameMotion(settings) &&
                 radio.decoder.configure(settings.profile, settings.routes, settings.effects))) {
                installed[fleet.selected] = settings;
                ++control.revision;
                std::printf("RR PROFILE %s\n", id.c_str());
                next = now;
            }
        } else if (line == "decoder offer" || line == "decoder web") {
            if (!fleet.local_stop_required)
                control.offer(radio, line == "decoder web" ? "web" : "handheld", now);
        } else if (line.rfind("decoder ", 0) == 0) {
            radio.local(line.substr(8), now);
            if (line == "decoder stop") fleet.local_stop_required = false;
            if (line != "decoder clear") control.reset();
        } else if (line.rfind("cab menu ", 0) == 0) {
            std::istringstream input(line.substr(9));
            Tick version{}, screen{};
            std::string key;
            int delta{};
            if ((input >> version >> screen >> key >> delta) &&
                fleet.navigate(control, version, screen, key, delta,
                    installed[fleet.selected] ? installed[fleet.selected]->profile :
                    railruntime::control::FunctionProfile{0, 0, 1000}, now)) {
                reporter = Reporter{};
                next = now;
                // Publish the new slot on the next tick without leaking old reports.
                continue;
            }
        } else if (line.rfind("cab turn ", 0) == 0) {
            std::istringstream input(line.substr(9));
            Tick version{};
            int detents{};
            char direction{};
            if (input >> version >> direction >> detents && (direction == 'F' || direction == 'R'))
                control.turn(radio, version, detents, direction == 'R', now);
        } else if (line.rfind("virtual ", 0) == 0 && !fleetMode) {
            // Recheck after advancing clocks, even if the HTTP snapshot matched.
            std::istringstream input(line.substr(8));
            Tick version{};
            std::string action;
            if (input >> version && version == control.revision && std::getline(input >> std::ws, action)) {
                if (action == "offer") control.offer(radio, "handheld", now);
                else if (action.rfind("dial ", 0) == 0) {
                    std::istringstream dial(action.substr(5));
                    int delta{}, limit{};
                    bool reverse{};
                    if (dial >> delta >> reverse >> limit)
                        control.dial(radio, delta, reverse, limit, now);
                } else control.command(radio, "handheld", action, now);
            }
        } else if (line.rfind("decision ", 0) == 0) {
            std::istringstream input(line.substr(9));
            Tick version{};
            std::string action;
            if (input >> version >> action && version == control.revision)
                control.command(radio, "handheld", action, now);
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
            if (grouped) {
                for (unsigned i = 1; i < fleet.count; ++i) {
                    auto& unit = *fleet.links[i];
                    unit.notify(unit.decoder.sample(now), now);
                }
            }
            next = now + sample_interval;
        }
        if (grouped) train.supervise(now);
        if (fleetMode)
            std::printf("RR FLEET %llu %u %d %d%s\n", static_cast<unsigned long long>(fleet.generation),
                        fleet.selected, fleet.local_stop_required, static_cast<int>(radio.loss), refreshed ? " updated" : "");
        reporter.update(radio.activeCab(), now, &radio.decoder);
        if (installed[fleet.selected])
            std::printf("RR SIM inhibited=%d trip=%d demand=%d speed=%d\n",
                        radio.decoder.inhibited(), radio.decoder.tripped(), radio.decoder.demand(), radio.decoder.motor());
        else
            report(radio.decoder);
        if (grouped) {
            std::printf("RR GROUP %d %d", train.target, train.limit());
            for (unsigned i = 0; i < fleet.count; ++i) {
                auto& l = *fleet.links[i];
                std::printf(" %d,%d,%d,%d,%d", l.decoder.demand(), l.decoder.motor(),
                    l.decoder.inhibited(), static_cast<int>(l.loss), l.cab.telemetry(now) != nullptr);
            }
            std::puts("");
            std::printf("RR CAB %s offer=%d acknowledged=%d\n",
                fleet.local_stop_required ? "uncertain" : control.owner != "none" ? "accepted" : "inhibited",
                control.offered != "none", train.target);
        } else report(radio.activeCab());
        std::printf("RR CONTROL %llu %s %s %s %d %s %s\n",
                    static_cast<unsigned long long>(control.revision), control.owner.c_str(),
                    control.offered.c_str(), state(radio.activeCab().display()), radio.activeCab().acknowledged(),
                    control.requester.empty() ? "none" : control.requester.c_str(),
                    control.reserved.empty() ? "none" : control.reserved.c_str());
        std::printf("RR MENU %llu %d %d %u\n", static_cast<unsigned long long>(control.menu.revision),
                    static_cast<int>(control.menu.page), control.menu.cursor, control.menu.step);
        radio.engineStats.report("decoder");
        radio.cabStats.report("cab");
        std::fflush(stdout);
    }
}
