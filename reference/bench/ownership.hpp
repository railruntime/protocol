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

    void turn(Link& radio, Tick version, int detents, bool reverse, Tick now) {
        if (version != revision || owner != "handheld" || radio.decoder.inhibited() ||
            radio.cab.display() != Display::accepted || detents < -40 || detents > 40) return;
        throttle::Inputs event{};
        event.detents = static_cast<std::int16_t>(detents);
        event.reverse = reverse;
        radio.press(event, now);
        ++revision;
        reconcile(radio);
    }

    void command(Link& radio, const std::string& actor, std::string_view line, Tick now) {
        const bool handheld = actor == "handheld";
        auto send = [&](std::string_view request) {
            if (!handheld) return radio.send(request, now);
            throttle::Inputs event{};
            event.reverse = radio.cab.acknowledged() < 0;
            if (request == "stop") event.stop = true;
            else if (request == "claim") event.claim = true;
            else if (request == "keep") event.keep = true;
            else if (request.size() == 6 && request.substr(0, 3) == "fn " &&
                     request[3] >= '0' && request[3] <= '7' && request[4] == ' ' &&
                     (request[5] == '0' || request[5] == '1')) {
                event.function = throttle::Function{static_cast<unsigned>(request[3] - '0'), request[5] == '1'};
            } else return radio.send(request, now);
            radio.press(event, now);
        };
        if (line == "stop") {
            send("stop");
            ++revision;
            reconcile(radio);
            return;
        }
        if (line == "claim") {
            if (offered != (handheld ? "handheld" : "web")) return;
            send("claim");
            offered = "none";
            if (!radio.decoder.inhibited()) owner = actor;
            ++revision;
            return;
        }
        if (owner != actor || radio.cab.display() != Display::accepted ||
            radio.decoder.inhibited()) return;
        if (line == "handoff") {
            if (radio.decoder.motor() || radio.cab.acknowledged()) return;
            send("stop");
            ++revision;
            reconcile(radio);
            if (radio.decoder.inhibited() && radio.cab.display() == Display::inhibited)
                offer(radio, handheld ? "web" : "handheld", now);
            return;
        }
        send(line);
        ++revision;
        reconcile(radio);
    }
};
}  // namespace railruntime::simulation
