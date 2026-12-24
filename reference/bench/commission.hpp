// SPDX-License-Identifier: GPL-3.0-only
#pragma once

// One process per report. Each scenario starts with fresh paired host fixtures.
// Emit only fixed labels and numeric observations, never roster strings.
static int commission(const Settings& settings, unsigned slot) {
    using railruntime::simulation::Link;
    auto start = [&](Link& link) {
        if (!settings.apply(link.decoder)) return false;
        link.local("offer", 0);
        link.send("claim", 10);
        link.notify(link.decoder.sample(11), 11);
        return link.cab.display() == Display::accepted && !link.decoder.inhibited() &&
               link.cab.telemetry(11);
    };
    auto record = [](const std::string& id, const char* stage, bool ok, const std::string& detail) {
        std::cout << id << '\t' << stage << '\t' << ok << '\t' << detail << '\n';
    };
    Link pair{1, slot};
    const bool claimed = start(pair);
    record("pairing.claim", "Pairing", claimed, "Pre-paired simulator · authenticated claim and telemetry");
    if (!claimed) return 0;

    for (unsigned i = 0; i < settings.profile.size(); ++i) {
        Link link{1, slot};
        bool ok = start(link);
        const auto& effect = settings.effects[i];
        link.send(effect.mode == railruntime::control::reverse_only ? "drive -10" : "drive 10", 20);
        const auto fn = "fn " + std::to_string(i);
        link.send(fn + " 1", 30);
        auto mask = [&](Tick now, unsigned expected) {
            link.notify(link.decoder.sample(now), now);
            const auto* sample = link.cab.telemetry(now);
            return sample && sample->functions && *sample->functions == expected;
        };
        const int duration = settings.profile[i];
        std::string detail = "F" + std::to_string(i);
        if (duration < 0) {
            ok = ok && link.cab.display() == Display::rejected && mask(31, 0);
            detail += " · expect disabled command rejection";
        } else {
            const int channel = settings.routes[i];
            const int level = link.decoder.levels()[channel - 1];
            ok = ok && mask(31, 1u << i) && level == effect.brightness;
            detail += " → AUX " + std::to_string(channel) + " · " + std::to_string(level) + "%";
            if (duration) {
                ok = ok && mask(29 + duration, 1u << i) && mask(30 + duration, 0);
                detail += " · " + std::to_string(duration) + " ms pulse";
            } else {
                link.send(fn + " 0", 40);
                ok = ok && mask(41, 0);
                detail += " · toggle";
            }
        }
        record("function.f" + std::to_string(i), "Functions", ok && !link.decoder.outputs(), detail);
    }

    const int limit = settings.performance.maximum * 10;
    // Allow even a 1%/s ramp to settle without consulting the model's
    // target. The launcher independently computes the expected magnitude.
    auto drive = [&](Link& link, Tick& now, int demand) {
        link.send("drive " + std::to_string(demand), ++now);
        if (settings.performance.momentum) {
            for (int i = 0; i < 25; ++i) {
                now += 4000;
                link.advance(now);
                link.send("keep", now);
            }
        }
        return !link.decoder.inhibited() && link.cab.acknowledged() == demand;
    };
    Tick now = 20;
    const int low = std::min(100, limit);
    const bool forward = drive(pair, now, low) && pair.decoder.motor() > 0;
    const bool zero = drive(pair, now, 0) && pair.decoder.motor() == 0;
    const bool reverse = zero && drive(pair, now, -low) && pair.decoder.motor() < 0;
    record("direction.sequence", "Direction", forward && zero && reverse, "Forward · brake to zero · reverse");
    for (int point : {10, 250, 500, 750, 1000}) {
        const int step = std::min(point, limit);
        for (int demand : {step, -step}) {
            Link link{1, slot};
            now = 20;
            const bool ok = start(link) && drive(link, now, demand);
            record("speed." + std::to_string(demand), "Speed calibration", ok,
                   std::to_string(link.decoder.motor()));
        }
        if (step == limit) break;
    }

    for (std::string_view scenario : {"Cab stop", "Local stop", "Trip and clear", "Lost stop · watchdog"}) {
        Link link{1, slot};
        bool ok = start(link);
        link.send("drive " + std::to_string(low), 20);
        link.advance(1020);
        ok = ok && link.decoder.motor() > 0;
        std::string id;
        if (scenario == "Cab stop") {
            id = "safety.cab_stop";
            link.send("stop", 1030);
        }
        else if (scenario == "Local stop") {
            id = "safety.local_stop";
            link.local("stop", 1030);
        }
        else if (scenario == "Trip and clear") {
            id = "safety.trip_clear";
            link.local("trip", 1030);
            ok = ok && link.decoder.tripped() && !link.decoder.motor();
            link.local("clear", 1040);
            ok = ok && !link.decoder.tripped();
        } else {
            id = "safety.watchdog";
            link.loss = Link::Loss::all;
            link.send("stop", 1030);
            link.advance(10 + window - 1);
            ok = ok && link.decoder.motor() && link.cabStats.dropped == 1;
            link.advance(10 + window);
            ok = ok && link.engineStats.watchdog == 1;
        }
        record(id, "Safety", ok && link.decoder.inhibited() && !link.decoder.motor(), std::string(scenario));
    }
    return 0;
}
