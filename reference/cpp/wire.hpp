// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <cstddef>
#include <cstdint>
#include <variant>
#include <optional>

namespace railruntime::wire {

inline constexpr std::size_t max_size = 90;

enum class Operation : std::uint8_t { claim = 1, drive, heartbeat, stop, function = 8 };
enum class Result : std::uint8_t {
    accepted, identity, target, format, version, boot, kind, demand,
    ticket, offer, session, direction
};
enum class Motion : std::uint8_t { unknown, stationary, moving };

struct Command {
    Operation operation{};
    std::uint64_t request_id{}, session{}, ticket{};
    std::int16_t demand{};
};

struct Offer {
    std::uint64_t ticket{};
};

struct Reply {
    Command request{};
    std::uint64_t request_boot{};
    Result result{};
    std::uint64_t session{}, ticket{};
    std::int16_t demand{};
};

struct Telemetry {
    std::uint64_t sequence{}, session{};
    std::int16_t demand{};
    Motion motion{};
    bool tripped{};
    std::optional<std::uint8_t> functions{};
};

struct Message {
    // Twelve wire bytes plus a local terminator. Zero-fill unused bytes.
    char sender[13]{}, target[13]{};
    std::uint64_t boot{};
    std::variant<Command, Offer, Reply, Telemetry> body{};
};

[[nodiscard]] bool is_valid(const Message&) noexcept;

// Failure leaves the caller's output untouched. Send only the returned byte count.
// These functions check wire fields only. They do not authorize operations.
[[nodiscard]] std::size_t encode(const Message&, std::uint8_t*, std::size_t capacity) noexcept;
[[nodiscard]] bool decode(const std::uint8_t*, std::size_t size, Message&) noexcept;

}  // namespace railruntime::wire
