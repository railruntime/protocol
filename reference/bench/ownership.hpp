// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <sstream>
#include "link.hpp"
#include "../cpp/menu.hpp"
#include <string>

namespace railruntime::simulation {

// A web gateway and handheld have distinct paired radios. Browser actors share the gateway.
struct Ownership {
    std::string owner{"none"};
    std::string offered{"none"};
    std::string requester, reserved;
    Tick requestedAt{};
    Tick revision{1};
    throttle::Menu menu;

    void reset() {
        menu.close();
        requester.clear();
        reserved.clear();
        owner = offered = "none";
        ++revision;
    }

    void reconcile(const Link& radio, Tick now) {
        if (!requester.empty() && now - requestedAt >= window) {
            requester.clear();
            ++revision;
        }
        if ((owner != "none" && radio.decoder.inhibited()) ||
            (offered != "none" && !radio.activeCab().offered())) reset();
    }

    void offer(Link& radio, const std::string& target, Tick now) {
        if (owner != "none" || offered != "none" || radio.decoder.tripped()) return;
        radio.route(target == "web");
        const auto offer = radio.decoder.input("offer", now);
        if (!offer || radio.loss == Link::Loss::all) {
            radio.notify(offer, now);
            return;
        }
        radio.notify(offer, now);
        if (radio.activeCab().offered()) {
            offered = target;
            ++revision;
        }
    }

    void turn(Link& radio, Tick version, int detents, bool reverse, Tick now) {
        if (menu.page != throttle::Menu::drive || version != revision || owner != "handheld" || radio.decoder.inhibited() ||
            radio.activeCab().display() != Display::accepted || detents < -40 || detents > 40) return;
        if (!radio.activeCab().acknowledged() && radio.decoder.motor() &&
            (radio.decoder.motor() < 0) != reverse) {
            ++revision;
            return;
        }
        throttle::Inputs event{};
        event.detents = static_cast<std::int16_t>(detents);
        event.reverse = reverse;
        radio.press(event, now, menu.step);
        ++revision;
        reconcile(radio, now);
    }

    // Virtual input mapper already applied detent scaling. The real simulated
    // cab owns the request sequence, decoder limits and acknowledgement.
    void dial(Link& radio, int delta, bool reverse, int limit, Tick now) {
        if (owner != "handheld" || radio.web || radio.decoder.inhibited() ||
            radio.cab.display() != Display::accepted || limit < 1 || limit > 1000 ||
            delta < -1000 || delta > 1000) return;
        const auto* sample = radio.cab.telemetry(now);
        if (!radio.cab.acknowledged() && (radio.decoder.motor() || !sample ||
            sample->motion != wire::Motion::stationary)) return;
        throttle::Inputs event{};
        event.detents = static_cast<std::int16_t>(delta);
        event.reverse = reverse;
        if (auto packet = radio.cab.press(event, now, 1, std::min(limit, radio.decoder.limit())))
            radio.deliver(radio.endpoint().packet(packet, true), now);
        ++revision;
        reconcile(radio, now);
    }

    void navigate(Link& radio, Tick version, Tick screen, std::string_view key, int delta,
                  const control::FunctionProfile& profile, Tick now) {
        using Menu = throttle::Menu;
        if (version != revision || screen != menu.revision) return;
        const auto before = menu.page;
        if (key == "back") menu.back();
        else if (key == "close") menu.close();
        else if (key == "scroll" && before != Menu::drive) menu.scroll(delta);
        else if (key == "select") {
            const auto action = menu.select();
            if (action == Menu::claim && offered == "handheld") {
                command(radio, "handheld", "claim", now);
                menu.close();
            } else if (action == Menu::function) {
                const auto slot = static_cast<unsigned>(menu.cursor);
                const auto* sample = radio.activeCab().telemetry(now);
                if (!sample || !sample->functions || profile[slot] < 0) return;
                const bool on = profile[slot] > 0 || !(*sample->functions & (1u << slot));
                command(radio, "handheld", "fn " + std::to_string(slot) + (on ? " 1" : " 0"), now);
            }
        }
        // Retire old dial gestures when crossing the drive/menu boundary.
        if ((before == Menu::drive) != (menu.page == Menu::drive) && owner == "handheld")
            ++revision;
    }

    void command(Link& radio, const std::string& actor, std::string_view line, Tick now) {
        const bool handheld = actor == "handheld";
        auto send = [&](std::string_view request) {
            if (!handheld) return radio.send(request, now);
            throttle::Inputs event{};
            event.reverse = radio.activeCab().acknowledged() < 0;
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
            menu.close();
            requester.clear();
            reserved.clear();
            radio.emergency(!handheld, now);
            ++revision;
            reconcile(radio, now);
            return;
        }
        if (line == "request") {
            if (owner == "none" || owner == actor || !requester.empty() ||
                radio.activeCab().display() != Display::accepted || radio.decoder.inhibited()) return;
            requester = actor;
            requestedAt = now;
            ++revision;
            return;
        }
        if (line == "cancel" || line == "decline") {
            if (!requester.empty() && (line == "cancel" ? actor == requester : actor == owner)) {
                requester.clear();
                ++revision;
            }
            return;
        }
        if (line == "claim") {
            if (!reserved.empty() && reserved != actor) return;
            if (offered != (handheld ? "handheld" : "web")) return;
            send("claim");
            offered = "none";
            reserved.clear();
            if (!radio.decoder.inhibited()) owner = actor;
            ++revision;
            return;
        }
        if (owner != actor || radio.activeCab().display() != Display::accepted ||
            radio.decoder.inhibited()) return;
        if (line == "handoff" || line == "approve") {
            if ((line == "approve") != !requester.empty()) return;
            const auto candidate = requester;
            const bool toWeb = candidate.empty() ? handheld : candidate != "handheld";
            if (radio.decoder.motor() || radio.activeCab().acknowledged()) return;
            requester.clear();
            send("stop");
            ++revision;
            reconcile(radio, now);
            if (radio.decoder.inhibited() && radio.activeCab().display() == Display::inhibited)
                offer(radio, toWeb ? "web" : "handheld", now);
            if (offered != "none") reserved = candidate;
            return;
        }
        if (line.rfind("drive ", 0) == 0) {
            std::istringstream input{std::string(line.substr(6))};
            int value;
            if (!(input >> value) || value < -radio.decoder.limit() || value > radio.decoder.limit()) return;
        }
        send(line);
        ++revision;
        reconcile(radio, now);
    }
};
}  // namespace railruntime::simulation
