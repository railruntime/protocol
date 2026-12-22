// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "link.hpp"
#include <string>

namespace railruntime::simulation {

// Two operator interfaces share one simulated paired radio. No firmware inputs.
struct Ownership {
    std::string owner{"none"};
    std::string offered{"none"};
    Tick revision{1};

    void reset() {
        owner = offered = "none";
        ++revision;
    }

    void reconcile(const Link& radio) {
        if ((owner != "none" && radio.decoder.inhibited()) ||
            (offered != "none" && !radio.cab.offered())) reset();
    }

    void offer(Link& radio, const std::string& target, Tick now) {
        if (owner != "none" || offered != "none" || radio.decoder.tripped()) return;
        const auto offer = radio.decoder.input("offer", now);
        if (!offer || radio.loss == Link::Loss::all) {
            radio.notify(offer, now);
            return;
        }
        radio.notify(offer, now);
        if (radio.cab.offered()) {
            offered = target;
            ++revision;
        }
    }

    void command(Link& radio, const std::string& actor, std::string_view line, Tick now) {
        const bool handheld = actor == "handheld";
        if (line == "stop") {
            radio.send("stop", now);
            ++revision;
            reconcile(radio);
            return;
        }
        if (line == "claim") {
            if (offered != (handheld ? "handheld" : "web")) return;
            radio.send("claim", now);
            offered = "none";
            if (!radio.decoder.inhibited()) owner = actor;
            ++revision;
            return;
        }
        if (owner != actor || radio.cab.display() != Display::accepted ||
            radio.decoder.inhibited()) return;
        if (line == "handoff") {
            if (radio.decoder.motor() || radio.cab.acknowledged()) return;
            radio.send("stop", now);
            ++revision;
            reconcile(radio);
            if (radio.decoder.inhibited() && radio.cab.display() == Display::inhibited)
                offer(radio, handheld ? "web" : "handheld", now);
            return;
        }
        radio.send(line, now);
        ++revision;
        reconcile(radio);
    }
};
}  // namespace railruntime::simulation
