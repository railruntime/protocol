// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "handheld.hpp"

namespace railruntime::throttle {

// Navigation has no transport side effects. The caller must recheck the
// current offer, ownership, function profile and telemetry before acting.
struct Menu {
    enum Page { drive, home, locomotive, functions, status, settings };
    enum Action { none, claim, function };
    Page page{drive};
    int cursor{};
    unsigned step{25};
    control::Tick revision{1};

    void close() noexcept {
        page = drive;
        cursor = 0;
        ++revision;
    }

    void back() noexcept {
        if (page == drive || page == home) {
            page = page == drive ? home : drive;
            cursor = 0;
        } else {
            cursor = page - locomotive;
            page = home;
        }
        ++revision;
    }

    void scroll(int delta) noexcept {
        const int count = page == home ? 4 : page == functions ? 8 :
                          page == settings ? 3 : page == status ? 2 : 1;
        cursor = (cursor + delta % count + count) % count;
        ++revision;
    }

    [[nodiscard]] Action select() noexcept {
        ++revision;
        switch (page) {
        case drive: page = home; break;
        case home:
            page = static_cast<Page>(locomotive + cursor);
            cursor = page == settings ? (step == 25 ? 0 : step == 50 ? 1 : 2) : 0;
            break;
        case locomotive: return claim;
        case functions: return function;
        case status: scroll(1); break;
        case settings:
            step = cursor == 0 ? 25u : cursor == 1 ? 50u : 100u;
            back();
            break;
        }
        return none;
    }
};
}  // namespace railruntime::throttle
