// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "wireless_control.hpp"
#include <cstdio>

namespace railruntime::wireless {
inline const char* state(Display value) {
    switch (value) {
        case Display::accepted: return "accepted";
        case Display::uncertain: return "uncertain";
        case Display::rejected: return "rejected";
        case Display::stale: return "stale";
        default: return "inhibited";
    }
}

inline void report(const Cab& cab) {
    std::printf("RR CAB %s offer=%d acknowledged=%d\n",
                state(cab.display()), cab.offered(), cab.acknowledged());
}

inline void report(const SimulatedDecoder& decoder) {
    std::printf("RR SIM inhibited=%d trip=%d demand=%d\n",
                decoder.inhibited(), decoder.tripped(), decoder.motor());
}

// Only emit a sample once. Periodic status must not make old data look fresh.
class Reporter {
public:
    void update(const Cab& cab, Tick now) {
        const auto* t = cab.telemetry(now);
        if (!t) {
            if (sequence_) std::puts("RR TEL unknown");
            sequence_ = 0;
            return;
        }
        if (sequence_ == t->sequence && boot_ == cab.boot()) return;
        sequence_ = t->sequence;
        boot_ = cab.boot();
        std::printf("RR TEL boot=%llu seq=%llu session=%llu demand=%d motion=%u trip=%d\n",
                    static_cast<unsigned long long>(boot_),
                    static_cast<unsigned long long>(sequence_),
                    static_cast<unsigned long long>(t->session), t->demand,
                    static_cast<unsigned>(t->motion), t->tripped);
    }
private:
    Tick boot_{}, sequence_{};
};
}  // namespace railruntime::wireless
