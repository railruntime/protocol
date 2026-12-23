// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "control.hpp"
#include <algorithm>

namespace railruntime::simulation {

// Magnitudes are percentages. Rates are percentage points per second.
struct Performance {
    int maximum{100}, acceleration{10}, braking{20};
    bool momentum{};

    bool valid() const noexcept {
        return maximum >= 1 && maximum <= 100 && acceleration >= 1 && acceleration <= 100 &&
               braking >= 1 && braking <= 100;
    }
};

// Keep fractional steps between frames. One unit is 0.001 percentage points.
// This is a simulated speed, never a measurement of physical standstill.
class Motion {
    Performance settings_{};
    control::Tick last_{};
    int speed_{};
public:
    bool configure(Performance settings) noexcept {
        if (speed_ || !settings.valid()) return false;
        settings_ = settings;
        return true;
    }

    int limit() const noexcept { return settings_.maximum * 10; }
    int speed() const noexcept {
        // Keep the final fraction visible until the model reaches zero.
        return (speed_ + (speed_ < 0 ? -99 : 99)) / 100;
    }

    void advance(control::Tick now, int demand, bool inhibited) noexcept {
        const auto elapsed = now >= last_ ? now - last_ : 0;
        last_ = now;
        if (inhibited) {
            speed_ = 0;
            return;
        }
        const int target = std::clamp(demand, -limit(), limit()) * 100;
        if (!settings_.momentum) {
            speed_ = target;
            return;
        }
        const bool accelerating = speed_ < 0 ? target < speed_ : speed_ > 0 ? target > speed_ : true;
        const int rate = accelerating ? settings_.acceleration : settings_.braking;
        const int step = static_cast<int>(std::min<control::Tick>(elapsed, 100000)) * rate;
        speed_ += std::clamp(target - speed_, -step, step);
    }
};
}  // namespace railruntime::simulation
