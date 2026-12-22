// SPDX-License-Identifier: GPL-3.0-only
#include "control.hpp"
#include <cstring>

namespace railruntime::control {
using namespace wire;

detail::Id::Id(std::string_view name) noexcept {
    if (!name.empty() && name.size() <= 12 && name.find('\0') == name.npos)
        std::memcpy(text, name.data(), name.size());
}

bool detail::Id::matches(std::string_view name) const noexcept {
    return text[0] && name == text;
}

namespace {
Message envelope(const detail::Id& from, const detail::Id& to, Tick boot) noexcept {
    Message m{};
    std::memcpy(m.sender, from.text, sizeof m.sender);
    std::memcpy(m.target, to.text, sizeof m.target);
    m.boot = boot;
    return m;
}

bool same(const Command& a, const Command& b) noexcept {
    return a.operation == b.operation && a.request_id == b.request_id &&
           a.session == b.session && a.ticket == b.ticket && a.demand == b.demand;
}
}  // namespace

Decoder::Decoder(std::string_view id, Tick boot, Tick window) noexcept
    : id_(id), boot_(boot), window_(window) {}

// Logical buttons stay engaged through dark phases. No timer callback can
// reassert an inhibited channel because all levels derive from active_.
Levels Decoder::levels() const noexcept {
    Levels result{};
    for (std::size_t i = 0; i < routes_.size(); ++i) {
        int channel = routes_[i];
        if (profile_[i] < 0 || !(active_ & (1u << i))) continue;
        const auto& e = effects_[i];
        if ((e.mode == forward_only && direction_ < 0) ||
            (e.mode == reverse_only && direction_ >= 0)) continue;
        if ((e.mode == flash || e.mode == alternate) &&
            ((now_ - started_[i]) / e.interval) % 2) {
            if (e.mode == flash) continue;
            channel = e.partner;
        }
        result[channel - 1] = e.brightness;
    }
    return result;
}

std::uint8_t Decoder::outputs() const noexcept {
    const auto values = levels();
    std::uint8_t mask = 0;
    for (std::size_t i = 0; i < values.size(); ++i)
        if (values[i]) mask |= static_cast<std::uint8_t>(1u << i);
    return mask;
}

bool Decoder::configure(const FunctionProfile& profile, const OutputMap& routes,
                        const Effects& effects) noexcept {
    if (demand_ || tripped_) return false;
    for (const int ms : profile)
        if (ms < -1 || (ms > 0 && ms < 100) || ms > 5000) return false;
    unsigned used = 0;
    for (std::size_t i = 0; i < routes.size(); ++i) {
        if (routes[i] < 1 || routes[i] > 8) return false;
        const auto& e = effects[i];
        if (e.mode < steady || e.mode > alternate || e.brightness < 1 || e.brightness > 100 ||
            e.interval < 100 || e.interval > 5000) return false;
        if (e.mode == alternate ? (e.partner < 1 || e.partner > 8 || e.partner == routes[i])
                                : e.partner != 0) return false;
        if (profile[i] < 0) continue;
        if (e.partner) {
            const unsigned other = 1u << (e.partner - 1);
            if (used & other) return false;
            used |= other;
        }
        const unsigned bit = 1u << (routes[i] - 1);
        if (used & bit) return false;
        used |= bit;
    }
    effects_ = effects;
    routes_ = routes;
    profile_ = profile;
    active_ = 0;
    return true;
}

void Decoder::inhibit() noexcept {
    session_ = ticket_ = expires_ = deadline_ = 0;
    demand_ = 0;
    direction_ = 0;
    active_ = 0;
    peer_ = detail::Id{};
}

void Decoder::trip() noexcept {
    tripped_ = true;
    inhibit();
}

void Decoder::advance(Tick now) noexcept {
    if (now < now_) {
        exhausted_ = true;
        inhibit();
        return;
    }
    now_ = now;
    for (std::size_t i = 0; i < profile_.size(); ++i) {
        if (profile_[i] > 0 && now - started_[i] >= static_cast<Tick>(profile_[i]))
            active_ &= static_cast<std::uint8_t>(~(1u << i));
    }
    if (ticket_ && now >= deadline_) inhibit();
}

bool Decoder::issue() noexcept {
    if (serial_ == UINT64_MAX || !window_ || now_ > UINT64_MAX - window_) {
        exhausted_ = true;
        inhibit();
        return false;
    }
    ticket_ = ++serial_;
    expires_ = now_ + window_;
    return true;
}

Outbound Decoder::authorize(Peer peer, Tick now) noexcept {
    advance(now);
    if (tripped_ || exhausted_ || ticket_ || !peer.may_control) return {};
    const detail::Id invited(peer.id);
    auto m = envelope(id_, invited, boot_);
    if (!issue()) return {};
    m.body = Offer{ticket_};
    if (!is_valid(m)) {
        inhibit();
        return {};
    }
    peer_ = invited;
    deadline_ = expires_;
    return m;
}

Result Decoder::apply(const Command& c, Peer peer, Motion feedback) noexcept {
    if (c.operation == Operation::stop) {
        inhibit();
        return Result::accepted;
    }
    if (!ticket_ || c.ticket != ticket_) return Result::ticket;
    if (c.operation == Operation::claim) {
        if (session_ || !peer_.matches(peer.id)) return Result::offer;
        session_ = ticket_;
    } else {
        if (!peer_.matches(peer.id) || c.session != session_) return Result::session;
        if (c.operation == Operation::function) {
            // Bits 0–2 select the logical slot. Bit 3 sets the desired state.
            const auto slot = static_cast<std::size_t>(c.demand & 7);
            if (profile_[slot] < 0) return Result::demand;
            const auto mask = static_cast<std::uint8_t>(1u << slot);
            if (c.demand & 8) {
                active_ |= mask;
                started_[slot] = now_;
            } else {
                active_ &= static_cast<std::uint8_t>(~mask);
            }
        } else if (c.operation == Operation::drive) {
            if (c.demand) {
                const int sign = c.demand > 0 ? 1 : -1;
                if (sign != direction_ && (demand_ || feedback != Motion::stationary)) {
                    inhibit();
                    return Result::direction;
                }
                direction_ = sign;
            }
            demand_ = c.demand;
        }
    }
    // The consumed ticket's issue time bounds the effect of delayed packets.
    deadline_ = expires_;
    return issue() ? Result::accepted : Result::ticket;
}

Outbound Decoder::receive(const Message& m, Peer peer, Tick now, Motion feedback) noexcept {
    advance(now);
    const auto* c = std::get_if<Command>(&m.body);
    if (!c || !is_valid(m) || peer.id != m.sender || !id_.matches(m.target) ||
        !(c->operation == Operation::stop ? peer.may_stop : peer.may_control)) return {};
    const auto result = m.boot == boot_ ? apply(*c, peer, feedback) : Result::boot;
    auto response = envelope(id_, detail::Id(peer.id), boot_);
    response.body = Reply{*c, m.boot, result, session_,
                          result == Result::accepted ? ticket_ : 0, demand_};
    if (!is_valid(response)) return {};
    return response;
}

Throttle::Throttle(std::string_view id, std::string_view decoder, Tick boot,
                   Tick timeout, Tick last_request_id) noexcept
    : id_(id), decoder_(decoder), boot_(boot), timeout_(timeout), serial_(last_request_id) {}

void Throttle::discard(Display state) noexcept {
    session_ = ticket_ = 0;
    demand_ = 0;
    pending_ = {};
    display_ = state;
}

void Throttle::reset() noexcept { discard(Display::inhibited); }

void Throttle::advance(Tick now) noexcept {
    if (now < now_) clock_fault_ = true;
    now_ = now;
    if (clock_fault_ || ((display_ == Display::uncertain || display_ == Display::accepted) &&
                         now_ - sent_ >= timeout_)) discard(Display::stale);
}

bool Throttle::addressed(const Message& m, std::string_view authenticated) const noexcept {
    return is_valid(m) && decoder_.matches(authenticated) && decoder_.matches(m.sender) &&
           id_.matches(m.target);
}

Outbound Throttle::send(Operation op, std::int16_t demand) noexcept {
    // Keep the last representable request ID available for an explicit Stop.
    if (serial_ == UINT64_MAX ||
        (op != Operation::stop && (!timeout_ || serial_ == UINT64_MAX - 1))) {
        discard(Display::stale);
        return {};
    }
    auto m = envelope(id_, decoder_, boot_);
    pending_ = Command{op, ++serial_, session_, ticket_, demand};
    m.body = pending_;
    if (!is_valid(m)) {
        discard(Display::stale);
        return {};
    }
    display_ = Display::uncertain;
    sent_ = now_;
    return m;
}

Outbound Throttle::claim(const Message& m, std::string_view authenticated, Tick now) noexcept {
    advance(now);
    const auto* offer = std::get_if<Offer>(&m.body);
    if (!offer || display_ != Display::inhibited || !addressed(m, authenticated) ||
        m.boot != boot_ || offer->ticket <= last_offer_) return {};
    last_offer_ = ticket_ = offer->ticket;
    return send(Operation::claim, 0);
}

Outbound Throttle::drive(int demand, Tick now) noexcept {
    advance(now);
    if (display_ != Display::accepted || demand < -1000 || demand > 1000) return {};
    return send(Operation::drive, static_cast<std::int16_t>(demand));
}

Outbound Throttle::function(int code, Tick now) noexcept {
    advance(now);
    if (display_ != Display::accepted || code < 0 || code > 15) return {};
    return send(Operation::function, static_cast<std::int16_t>(code));
}

Outbound Throttle::heartbeat(Tick now) noexcept {
    advance(now);
    if (display_ != Display::accepted) return {};
    return send(Operation::heartbeat, 0);
}

Outbound Throttle::stop(Tick now) noexcept {
    advance(now);
    reset();
    return send(Operation::stop, 0);
}

bool Throttle::acknowledge(const Message& m, std::string_view authenticated, Tick now) noexcept {
    advance(now);
    const auto* r = std::get_if<Reply>(&m.body);
    if (!r || !addressed(m, authenticated) || display_ != Display::uncertain ||
        r->request_boot != boot_ || !same(r->request, pending_)) return false;
    if (m.boot != boot_) {
        discard(Display::stale);
        return false;
    }
    if (r->result != Result::accepted) {
        discard(Display::rejected);
    } else if (pending_.operation == Operation::stop) {
        reset();
    } else {
        session_ = r->session;
        ticket_ = r->ticket;
        demand_ = r->demand;
        pending_ = {};
        display_ = Display::accepted;
    }
    return true;
}
}  // namespace railruntime::control
