// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "ownership.hpp"
#include <array>

namespace railruntime::simulation {

// Each slot owns its pairing, endpoint clocks and diagnostics. One panel
// addresses one slot at a time. Only inhibited peers may be parked.
struct Fleet {
    std::array<std::optional<Link>, 4> links;
    unsigned count{1}, selected{};
    Tick generation{};
    bool local_stop_required{};

    Link& current() { return *links[selected]; }

    void restart(std::uint32_t epoch, std::string_view suffix = {}) {
        for (unsigned i = 0; i < count; ++i) links[i].emplace(epoch, i, suffix);
        ++generation;
        local_stop_required = false;
    }

    bool navigate(Ownership& c, Tick version, Tick screen, std::string_view key, int delta,
                  const control::FunctionProfile& profile, Tick now) {
        using Menu = throttle::Menu;
        auto& menu = c.menu;
        auto& radio = current();
        if (version != c.revision || screen != menu.revision) return false;
        if (count > 1 && menu.page == Menu::locomotive) {
            if (key == "scroll") {
                const int n = static_cast<int>(count);
                menu.cursor = (menu.cursor + delta % n + n) % n;
                ++menu.revision;
                return false;
            }
            if (key == "select" && menu.cursor != static_cast<int>(selected)) {
                ++menu.revision;
                if (menu.cursor < 0 || static_cast<unsigned>(menu.cursor) >= count ||
                    local_stop_required || c.owner != "none" || c.offered != "none" ||
                    !radio.decoder.inhibited() || radio.decoder.motor() ||
                    !links[static_cast<unsigned>(menu.cursor)]->decoder.inhibited()) return false;
                selected = static_cast<unsigned>(menu.cursor);
                ++generation;
                ++c.revision;
                return true;
            }
            if (key == "select" && c.owner == "handheld") {
                ++menu.revision;
                if (radio.cab.display() != Display::accepted || radio.cab.acknowledged() ||
                    radio.decoder.motor()) return false;
                c.command(radio, "handheld", "stop", now);
                local_stop_required = !radio.decoder.inhibited() || radio.cab.display() != Display::inhibited;
                menu.page = Menu::locomotive;
                menu.cursor = static_cast<int>(selected);
                return false;
            }
        }
        const auto before = menu.page;
        c.navigate(radio, version, screen, key, delta, profile, now);
        if (before == Menu::home && menu.page == Menu::locomotive)
            menu.cursor = static_cast<int>(selected);
        return false;
    }
};
}  // namespace railruntime::simulation
