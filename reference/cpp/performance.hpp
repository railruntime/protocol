// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "control.hpp"
#include <algorithm>
#include <cstdlib>

namespace railruntime::simulation {

// Magnitudes are percentages. Rates are percentage points per second.
struct Performance {
    int maximum{100}, acceleration{10}, braking{20};
    bool momentum{};
    // Absolute output percentages at 25, 50, 75 and 100% logical demand.
    std::array<int, 4> curve{25, 50, 75, 100};
    int minimum{}, forward{}, reverse{};

    bool valid() const noexcept {
        if (minimum < 0 || minimum > 25 || forward < -20 || forward > 20 ||
            reverse < -20 || reverse > 20 || curve.front() < 1 || curve.back() > 100 ||
            !std::is_sorted(curve.begin(), curve.end())) return false;
        return maximum >= 1 && maximum <= 100 && acceleration >= 1 && acceleration <= 100 &&
               braking >= 1 && braking <= 100;
    }

    // Signed tenths of a percent. Apply the floor only to a nonzero target,
    // never to speed during a braking ramp. Round once after compensation.
    int target(int demand) const noexcept {
        if (!demand) return 0;
        const int magnitude = std::abs(std::clamp(demand, -maximum * 10, maximum * 10));
        const auto index = static_cast<std::size_t>((magnitude - 1) / 250);
        const int offset = (magnitude - 1) % 250 + 1;
        const int lower = index ? curve[index - 1] : 0;
        const int weighted = lower * (250 - offset) + curve[index] * offset;
        const int gain = 100 + (demand < 0 ? reverse : forward);
        const int value = std::max({1, minimum * 10, (weighted * gain + 1250) / 2500});
        return (demand < 0 ? -1 : 1) * std::min(value, maximum * 10);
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
        const int target = settings_.target(demand) * 100;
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
