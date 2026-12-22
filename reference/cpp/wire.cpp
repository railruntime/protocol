// SPDX-License-Identifier: GPL-3.0-only
#include "wire.hpp"

#include <cstring>

namespace railruntime::wire {
namespace {
using Byte = std::uint8_t;
using Count = std::uint64_t;
constexpr Byte offer = 5, reply = 6, telemetry = 7, outputs = 9;

constexpr std::size_t length(Byte kind) {
    switch (kind) {
        case 1: case 2: case 3: case 4: case 8: return 62;
        case offer: return 44;
        case reply: return 90;
        case telemetry: return 56;
        case outputs: return 57;
        default: return 0;
    }
}

bool valid_id(const char (&id)[13]) {
    if (!id[0] || id[12]) return false;
    bool padding = false;
    for (char c : id) {
        if (!c) padding = true;
        else if (padding || !((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                              (c >= '0' && c <= '9') || c == '-' || c == '_')) return false;
    }
    return true;
}

bool valid_demand(int value) {
    return value >= -1000 && value <= 1000;
}

bool valid(const Command& c) {
    if (!c.request_id) return false;
    switch (c.operation) {
        case Operation::claim: return !c.session && c.ticket && !c.demand;
        case Operation::drive: return c.session && c.ticket && valid_demand(c.demand);
        case Operation::function: return c.session && c.ticket && c.demand >= 0 && c.demand < 16;
        case Operation::heartbeat: return c.session && c.ticket && !c.demand;
        case Operation::stop: return !c.session && !c.ticket && !c.demand;
        default: return false;
    }
}

bool valid(const Reply& r, Count boot) {
    const Command& c = r.request;
    if (!valid(c) || !r.request_boot || r.result > Result::direction ||
        !valid_demand(r.demand) || (!r.session && r.demand)) return false;
    if (r.result != Result::accepted) return !r.ticket;
    if (boot != r.request_boot) return false;
    if (c.operation == Operation::stop) return !r.session && !r.ticket;
    return r.session == (c.session ? c.session : c.ticket) && r.ticket > c.ticket &&
           (c.operation == Operation::heartbeat || c.operation == Operation::function || r.demand == c.demand);
}

// The same semantic checks run before encoding and after parsing.
Byte checked_kind(const Message& m) {
    if (!m.boot || !valid_id(m.sender) || !valid_id(m.target) ||
        std::memcmp(m.sender, m.target, 12) == 0) return 0;
    if (auto c = std::get_if<Command>(&m.body))
        return valid(*c) ? static_cast<Byte>(c->operation) : 0;
    if (auto o = std::get_if<Offer>(&m.body)) return o->ticket ? offer : 0;
    if (auto r = std::get_if<Reply>(&m.body)) return valid(*r, m.boot) ? reply : 0;
    auto t = std::get_if<Telemetry>(&m.body);
    if (!t || !t->sequence || t->motion > Motion::moving || !valid_demand(t->demand) ||
        (t->tripped && t->session) || (!t->session && t->demand)) return 0;
    if (!t->session && t->functions.value_or(0)) return 0;
    return t->functions ? outputs : telemetry;
}

void put(Byte* p, Count value) {
    for (int i = 7; i >= 0; --i) {
        p[i] = static_cast<Byte>(value);
        value >>= 8;
    }
}

Count get(const Byte* p) {
    Count value = 0;
    for (int i = 0; i < 8; ++i) value = (value << 8) | p[i];
    return value;
}

void put_demand(Byte* p, std::int16_t value) {
    const auto bits = static_cast<std::uint16_t>(value);
    p[0] = static_cast<Byte>(bits >> 8);
    p[1] = static_cast<Byte>(bits);
}

std::int16_t get_demand(const Byte* p) {
    const auto bits = std::int32_t{p[0]} * 256 + p[1];
    return static_cast<std::int16_t>(bits >= 32768 ? bits - 65536 : bits);
}

void put_command(Byte* p, const Command& c) {
    put(p, c.request_id);
    put(p + 8, c.session);
    put(p + 16, c.ticket);
    put_demand(p + 24, c.demand);
}

Command get_command(const Byte* p, Byte op) {
    return {static_cast<Operation>(op), get(p), get(p + 8), get(p + 16), get_demand(p + 24)};
}
}  // namespace

bool is_valid(const Message& m) noexcept { return checked_kind(m) != 0; }

std::size_t encode(const Message& m, Byte* p, std::size_t capacity) noexcept {
    const Byte kind = checked_kind(m);
    const auto size = length(kind);
    if (!p || !size || capacity < size) return 0;
    p[0] = 0x52;
    p[1] = 0x52;
    p[2] = 1;
    p[3] = kind;
    std::memcpy(p + 4, m.sender, 12);
    std::memcpy(p + 16, m.target, 12);
    put(p + 28, m.boot);
    if (auto c = std::get_if<Command>(&m.body)) {
        put_command(p + 36, *c);
    } else if (auto o = std::get_if<Offer>(&m.body)) {
        put(p + 36, o->ticket);
    } else if (auto r = std::get_if<Reply>(&m.body)) {
        p[36] = static_cast<Byte>(r->request.operation);
        p[37] = static_cast<Byte>(r->result);
        put(p + 38, r->request_boot);
        put_command(p + 46, r->request);
        put(p + 72, r->session);
        put(p + 80, r->ticket);
        put_demand(p + 88, r->demand);
    } else {
        const auto& t = *std::get_if<Telemetry>(&m.body);
        put(p + 36, t.sequence);
        put(p + 44, t.session);
        put_demand(p + 52, t.demand);
        p[54] = static_cast<Byte>(t.motion);
        p[55] = t.tripped;
        if (t.functions) p[56] = *t.functions;
    }
    return size;
}

bool decode(const Byte* p, std::size_t size, Message& out) noexcept {
    if (!p || size < 4 || p[0] != 0x52 || p[1] != 0x52 || p[2] != 1 ||
        size != length(p[3])) return false;
    Message m{};
    std::memcpy(m.sender, p + 4, 12);
    std::memcpy(m.target, p + 16, 12);
    m.boot = get(p + 28);
    switch (p[3]) {
        case offer:
            m.body = Offer{get(p + 36)};
            break;
        case reply:
            m.body = Reply{get_command(p + 46, p[36]), get(p + 38), static_cast<Result>(p[37]),
                           get(p + 72), get(p + 80), get_demand(p + 88)};
            break;
        case outputs:
        case telemetry:
            if (p[55] > 1) return false;
            m.body = Telemetry{get(p + 36), get(p + 44), get_demand(p + 52),
                               static_cast<Motion>(p[54]), p[55] != 0,
                               p[3] == outputs ? std::optional<Byte>{p[56]} : std::nullopt};
            break;
        default:
            m.body = get_command(p + 36, p[3]);
    }
    if (checked_kind(m) != p[3]) return false;
    out = m;
    return true;
}
}  // namespace railruntime::wire
