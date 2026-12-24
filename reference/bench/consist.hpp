// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "fleet.hpp"
#include <sstream>

namespace railruntime::simulation {

struct Mount {
    bool grouped{}, reversed{};
    int trim{};
    int project(int demand) const {
        const int magnitude = (std::abs(demand) * (100 + trim) + 50) / 100;
        return (demand < 0) != reversed ? -magnitude : magnitude;
    }
};

// Host-only coordinator. Each decoder has an independent session and watchdog.
// A partial command never grants permission to continue with fewer units.
struct Consist {
    Fleet& fleet;
    Ownership& control;
    std::array<Mount, 4> mounts{};
    int target{};

    template<class F> bool every(F check) const {
        for (unsigned i = 0; i < fleet.count; ++i)
            if (!check(*fleet.links[i])) return false;
        return true;
    }

    bool stopped() const {
        return !target && every([](const Link& l) { return !l.decoder.motor() && !l.decoder.demand(); });
    }

    int limit() const {
        int cap = 1000;
        for (unsigned i = 0; i < fleet.count; ++i)
            cap = std::min(cap, (fleet.links[i]->decoder.limit() * 100 + 49) / (100 + mounts[i].trim));
        return cap;
    }

    void stop(Tick now, bool fault) {
        for (unsigned i = 0; i < fleet.count; ++i) fleet.links[i]->send("stop", now);
        fleet.local_stop_required |= fault || !every([](const Link& l) {
            return l.decoder.inhibited() && l.cab.display() == Display::inhibited;
        });
        target = 0;
        control.reset();
    }

    bool accepted() const {
        return every([](const Link& l) {
            return l.cab.display() == Display::accepted && !l.decoder.inhibited() &&
                l.cab.acknowledged() == l.decoder.demand();
        });
    }

    void supervise(Tick now) {
        if (control.owner != "none" && (!accepted() ||
            !every([now](Link& l) { return l.cab.telemetry(now) != nullptr; }))) stop(now, true);
        if (control.offered != "none" && !every([](const Link& l) { return l.cab.offered(); }))
            stop(now, false);
    }

    void claim(Tick now) {
        if (control.offered != "handheld" || fleet.local_stop_required) return;
        for (unsigned i = 0; i < fleet.count; ++i) fleet.links[i]->send("claim", now);
        if (!accepted()) return stop(now, true);
        control.owner = "handheld";
        control.offered = "none";
        control.menu.close();
        ++control.revision;
    }

    void drive(int demand, Tick now) {
        if (control.owner != "handheld" || std::abs(demand) > limit()) return;
        ++control.revision;
        for (unsigned i = 0; i < fleet.count; ++i) {
            const auto& d = fleet.links[i]->decoder;
            const int unit = mounts[i].project(demand);
            if (unit * d.motor() < 0 || unit * d.demand() < 0) return;
        }
        for (unsigned i = 0; i < fleet.count; ++i)
            fleet.links[i]->send("drive " + std::to_string(mounts[i].project(demand)), now);
        if (!accepted()) return stop(now, true);
        target = demand;
    }

    void handle(const std::string& line, const control::FunctionProfile& profile, Tick now) {
        using Menu = throttle::Menu;
        auto& menu = control.menu;
        auto& lead = fleet.current();
        if (line == "decoder stop" || line == "decoder trip" || line == "decoder clear") {
            for (unsigned i = 0; i < fleet.count; ++i) fleet.links[i]->local(line.substr(8), now);
            if (line != "decoder clear") {
                fleet.local_stop_required = false;
                target = 0;
                control.reset();
            }
        } else if (line == "decoder offer") {
            if (fleet.local_stop_required || control.owner != "none" || control.offered != "none" ||
                !every([](const Link& l){ return l.decoder.inhibited() && !l.decoder.tripped(); })) return;
            for (unsigned i = 0; i < fleet.count; ++i) fleet.links[i]->local("offer", now);
            if (!every([](const Link& l){ return l.cab.offered(); })) return stop(now, true);
            control.offered = "handheld";
            ++control.revision;
        } else if (line == "cab claim") claim(now);
        else if (line == "cab stop") stop(now, false);
        else if (line == "cab keep" && control.owner == "handheld") {
            for (unsigned i = 0; i < fleet.count; ++i) fleet.links[i]->send("keep", now);
            ++control.revision;
            if (!accepted()) stop(now, true);
        } else if (line.rfind("cab drive ", 0) == 0) {
            int demand{};
            if (std::istringstream(line.substr(10)) >> demand && demand >= -1000 && demand <= 1000)
                drive(demand, now);
        } else if (line.rfind("cab turn ", 0) == 0) {
            Tick version{};
            int steps{};
            char direction{};
            if (!(std::istringstream(line.substr(9)) >> version >> direction >> steps) ||
                version != control.revision || menu.page != Menu::drive || steps < -40 || steps > 40 ||
                (direction != 'F' && direction != 'R')) return;
            const int sign = direction == 'R' ? -1 : 1;
            const int value = std::clamp(std::abs(target) + steps * static_cast<int>(menu.step), 0, limit());
            drive(target * sign < 0 ? 0 : sign * value, now);
        } else if (line.rfind("cab menu ", 0) == 0) {
            Tick version{}, screen{};
            std::string key;
            int delta{};
            if (!(std::istringstream(line.substr(9)) >> version >> screen >> key >> delta) ||
                version != control.revision || screen != menu.revision) return;
            if (menu.page == Menu::locomotive && key == "select") {
                if (control.owner == "handheld" && stopped()) stop(now, false);
                else claim(now);
            } else control.navigate(lead, version, screen, key, delta, profile, now);
        } else if (line.rfind("cab fn ", 0) == 0) {
            control.command(lead, "handheld", line.substr(4), now);
        }
    }
};
}  // namespace railruntime::simulation
