// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <array>
#include <cstdint>
#include <cstring>
#include <string_view>

namespace railruntime::discovery {
using Address = std::array<std::uint8_t, 6>;
using Frame = std::array<std::uint8_t, 21>;
enum class Role : std::uint8_t { decoder = 1, throttle = 2 };
enum class Event { ignored, found, refreshed, echo, conflict, expired, failed };

struct Advertisement {
    char id[13]{};
    Role role{};
    std::uint32_t sequence{};
    bool echo{};
};

inline bool valid_id(std::string_view id) noexcept {
    if (id.empty() || id.size() > 12) return false;
    for (char c : id)
        if (!(('a' <= c && c <= 'z') || ('A' <= c && c <= 'Z') ||
              ('0' <= c && c <= '9') || c == '-' || c == '_')) return false;
    return true;
}

inline bool encode(std::string_view id, Role role, std::uint32_t seq, bool echo,
                   Frame& frame) noexcept {
    if (!valid_id(id) || !seq || (role != Role::decoder && role != Role::throttle))
        return false;
    frame = {0x52, 0x44, 1, static_cast<std::uint8_t>(echo ? 2 : 1),
             static_cast<std::uint8_t>(role)};
    std::memcpy(frame.data() + 5, id.data(), id.size());
    for (unsigned i = 0; i < 4; ++i)
        frame[17 + i] = static_cast<std::uint8_t>(seq >> (24 - 8*i));
    return true;
}

inline bool decode(const Frame& frame, Advertisement& out) noexcept {
    Advertisement a{};
    std::memcpy(a.id, frame.data() + 5, 12);
    a.role = static_cast<Role>(frame[4]);
    a.echo = frame[3] == 2;
    for (unsigned i = 17; i < frame.size(); ++i)
        a.sequence = (a.sequence << 8) | frame[i];
    Frame canonical{};
    if (!encode(a.id, a.role, a.sequence, a.echo, canonical) || canonical != frame)
        return false;
    out = a;
    return true;
}

// One volatile routing entry for a configured bench peer. Never a control grant.
class Listener {
public:
    Listener(Role local, std::string_view expected) : local_(local) {
        if (valid_id(expected)) std::memcpy(expected_, expected.data(), expected.size());
    }

    template<class Radio>
    Event expire(Radio& radio, std::uint64_t now) {
        if (!last_ || now - seen_ < 5000) return Event::ignored;
        if (!radio.remove(address_)) return Event::failed;
        last_ = 0;
        return Event::expired;
    }

    template<class Radio>
    Event receive(Radio& radio, const Address& source, bool broadcast, const Frame& frame,
                  std::uint64_t now, std::uint32_t sent) {
        Advertisement a{};
        if (source == Address{} || (source[0] & 1) || !decode(frame, a) ||
            a.role == local_ || std::string_view(a.id) != expected_ || a.echo == broadcast)
            return Event::ignored;
        if (last_ && source != address_) return Event::conflict;
        if (a.echo) {
            if (!last_ || a.sequence != sent || sent == echoed_) return Event::ignored;
            echoed_ = sent;
            return Event::echo;
        }
        if (a.sequence <= last_) return Event::ignored;
        const bool fresh = last_ == 0;
        if (fresh && !radio.add(source)) return Event::failed;
        address_ = source;
        last_ = a.sequence;
        seen_ = now;
        return fresh ? Event::found : Event::refreshed;
    }

private:
    Role local_;
    char expected_[13]{};
    Address address_{};
    std::uint32_t last_{}, echoed_{};
    std::uint64_t seen_{};
};
}  // namespace railruntime::discovery
