// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "wire.hpp"
#include <optional>
#include <array>
#include <string_view>

namespace railruntime::control {

using Tick = std::uint64_t;
using Outbound = std::optional<wire::Message>;

// Supplied by a trusted transport adapter, never derived from a packet header.
struct Peer {
    std::string_view id;
    bool may_control;
    bool may_stop;
};

namespace detail {
struct Id {
    char text[13]{};
    explicit Id(std::string_view name = {}) noexcept;
    bool matches(std::string_view name) const noexcept;
};
}  // namespace detail

// Millisecond timers. -1 disables a slot, zero latches it.
// One-based simulated channels. The radio always addresses logical slots.
using OutputMap = std::array<int, 8>;
inline constexpr OutputMap identity{1, 2, 3, 4, 5, 6, 7, 8};
using FunctionProfile = std::array<int, 8>;

enum Behavior { steady, forward_only, reverse_only, flash, alternate };
struct Effect {
    int mode = steady, brightness = 100, interval = 500, partner = 0;
};
using Effects = std::array<Effect, 8>;
using Levels = std::array<int, 8>;

class Decoder {
public:
    Decoder(std::string_view id, Tick boot, Tick window) noexcept;
    Decoder(const Decoder&) = delete;
    Decoder& operator=(const Decoder&) = delete;

    void advance(Tick now) noexcept;
    void inhibit() noexcept;
    bool configure(const FunctionProfile& profile, const OutputMap& routes = identity,
                   const Effects& effects = {}) noexcept;
    void trip() noexcept;
    void clear_trip() noexcept { tripped_ = false; }
    [[nodiscard]] Outbound authorize(Peer peer, Tick now) noexcept;
    [[nodiscard]] Outbound receive(const wire::Message&, Peer peer, Tick now,
                                   wire::Motion feedback = wire::Motion::unknown) noexcept;

    bool inhibited() const noexcept { return session_ == 0; }
    bool tripped() const noexcept { return tripped_; }
    bool exhausted() const noexcept { return exhausted_; }
    Tick session() const noexcept { return session_; }
    std::uint8_t functions() const noexcept { return active_; }
    Levels levels() const noexcept;
    std::uint8_t outputs() const noexcept;
    Tick deadline() const noexcept { return deadline_; }
    std::int16_t demand() const noexcept { return demand_; }

private:
    bool issue() noexcept;
    wire::Result apply(const wire::Command&, Peer, wire::Motion) noexcept;
    detail::Id id_, peer_;
    Tick boot_, window_, now_{}, serial_{}, session_{}, ticket_{}, expires_{}, deadline_{};
    std::int16_t demand_{};
    int direction_{};
    OutputMap routes_ = identity;
    Effects effects_{};
    std::uint8_t active_{};
    FunctionProfile profile_{0, 0, 1000, 0, 0, 0, 0, 0};
    std::array<Tick, 8> started_{};
    bool tripped_{}, exhausted_{};
};

enum class Display { inhibited, uncertain, accepted, rejected, stale };

class Throttle {
public:
    // Bind to one independently confirmed decoder incarnation.
    Throttle(std::string_view id, std::string_view decoder, Tick boot,
             Tick timeout, Tick last_request_id) noexcept;
    Throttle(const Throttle&) = delete;
    Throttle& operator=(const Throttle&) = delete;

    void advance(Tick now) noexcept;
    void reset() noexcept;
    [[nodiscard]] Outbound claim(const wire::Message& offer, std::string_view authenticated,
                                 Tick now) noexcept;
    [[nodiscard]] Outbound drive(int demand, Tick now) noexcept;
    [[nodiscard]] Outbound function(int code, Tick now) noexcept;
    [[nodiscard]] Outbound heartbeat(Tick now) noexcept;
    [[nodiscard]] Outbound stop(Tick now) noexcept;
    [[nodiscard]] bool acknowledge(const wire::Message&, std::string_view authenticated,
                                   Tick now) noexcept;

    Display display() const noexcept { return display_; }
    Tick last_request_id() const noexcept { return serial_; }
    std::int16_t acknowledged_demand() const noexcept { return demand_; }

private:
    bool addressed(const wire::Message&, std::string_view) const noexcept;
    Outbound send(wire::Operation, std::int16_t) noexcept;
    void discard(Display) noexcept;
    detail::Id id_, decoder_;
    Tick boot_, timeout_, serial_, now_{}, sent_{}, session_{}, ticket_{}, last_offer_{};
    std::int16_t demand_{};
    wire::Command pending_{};
    Display display_{Display::inhibited};
    bool clock_fault_{};
};

}  // namespace railruntime::control
