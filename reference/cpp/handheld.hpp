// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "control.hpp"
#include <algorithm>

namespace railruntime::throttle {

// Detents and button events are consumed once. Direction and stop are levels.
// The board adapter owns electrical polarity, quadrature and debouncing.
struct Function {
    unsigned slot;
    bool on;
};
struct Inputs {
    std::int16_t detents{};
    bool reverse{}, stop{}, claim{}, keep{};
    std::optional<Function> function{};
};

struct Screen {
    control::Display status{};
    std::int16_t acknowledged{};
    bool reverse{}, stop{}, input_fault{};
};

class Board {
public:
    virtual bool sample(Inputs&) noexcept = 0;
    virtual void render(const Screen&) noexcept = 0;
protected:
    ~Board() = default;
};

class Panel {
public:
    Panel(Board& board, control::Throttle& cab, unsigned step = 25, int limit = 1000) noexcept
        : board_(board), cab_(cab), step_(step <= 1000 ? static_cast<int>(step) : 0),
          limit_(std::clamp(limit, 0, 1000)) {}

    // Only pass offers from an authenticated transport. Polling is never
    // permission to claim, restore a target or renew a session automatically.
    [[nodiscard]] control::Outbound poll(control::Tick now,
                                         const control::Outbound& offer = {},
                                         std::string_view sender = {}) noexcept {
        cab_.advance(now);
        Inputs in{};
        const bool valid = board_.sample(in);
        control::Outbound packet;
        if (!valid || in.stop) {
            if (!held_) packet = cab_.stop(now);
            held_ = true;
        } else if (held_) {
            held_ = false;  // discard events accumulated while stopped
        } else if (in.claim && offer && cab_.display() == control::Display::inhibited) {
            packet = cab_.claim(*offer, sender, now);
        } else if (cab_.display() == control::Display::accepted) {
            packet = action(in, now);
        }
        board_.render({cab_.display(), cab_.acknowledged_demand(), in.reverse,
                       in.stop, !valid});
        return packet;
    }

private:
    control::Outbound action(const Inputs& in, control::Tick now) noexcept {
        const int last = cab_.acknowledged_demand();
        // A direction change requests zero first. Only a later detent after
        // acknowledgement may request motion in the new direction.
        if (last && (last < 0) != in.reverse) return cab_.drive(0, now);
        if (in.detents && step_) {
            const int magnitude = last < 0 ? -last : last;
            const int next = std::clamp(magnitude + in.detents * step_, 0, limit_);
            if (next != magnitude) return cab_.drive(in.reverse ? -next : next, now);
            return {};
        }
        if (in.function && in.function->slot < 8)
            return cab_.function(static_cast<int>(in.function->slot) | (in.function->on ? 8 : 0), now);
        if (in.keep) return cab_.heartbeat(now);
        return {};
    }

    Board& board_;
    control::Throttle& cab_;
    int step_, limit_;
    bool held_{};
};

}  // namespace railruntime::throttle
