// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "control.hpp"
#include "handheld.hpp"
#include "pairing.hpp"
#include "performance.hpp"

namespace railruntime::wireless {
using pairing::Record;
using control::Tick;
using control::Outbound;
using control::Display;
using Frame = std::array<std::uint8_t, 4 + wire::max_size + 32>;
constexpr Tick sample_interval = 500, sample_timeout = 2000;
constexpr Tick window = 10000;  // Milliseconds for manual bench input only.

inline std::string_view name(const pairing::Identity& i) {
    return {i.id.data(), i.id.size()};
}

template<class Mac>
bool seal(const Record& r, Mac& mac, const wire::Message& m, Frame& out) {
    if (!r.paired() || !wire::is_valid(m) ||
        name(r.local) != m.sender || name(r.peer) != m.target) return false;
    out = {0x52, 0x57, 1};
    const auto length = wire::encode(m, out.data() + 4, wire::max_size);
    out[3] = static_cast<std::uint8_t>(length);
    return length && mac.sign(out);
}

template<class Mac>
Outbound open(const Record& r, Mac& mac, const pairing::Address& source, const Frame& f) {
    if (!r.paired() || source != r.peer.mac || f[0] != 0x52 || f[1] != 0x57 ||
        f[2] != 1 || f[3] > wire::max_size || !mac.verify(f)) return {};
    for (std::size_t i = 4u + f[3]; i < f.size() - 32; ++i)
        if (f[i]) return {};
    wire::Message m{};
    if (!wire::decode(f.data() + 4, f[3], m) ||
        name(r.peer) != m.sender || name(r.local) != m.target) return {};
    return m;
}

// Direct response by default. Roster simulations can opt into momentum.
class SimulatedDecoder {
public:
    SimulatedDecoder(const Record& r, Tick boot)
        : decoder_(name(r.local), boot, window), peer_{name(r.peer), true, true} {
        std::memcpy(sample_.sender, r.local.id.data(), 12);
        std::memcpy(sample_.target, r.peer.id.data(), 12);
        sample_.boot = boot;
    }

    // Host fixtures may route telemetry and offers to another provisioned
    // peer. The underlying decoder still checks the exact granted identity.
    void routeTo(const Record& pairing) {
        peer_ = {name(pairing.peer), true, true};
        std::memcpy(sample_.target, pairing.peer.id.data(), 12);
    }

    // Sampling advances local time but cannot issue or renew a ticket.
    Outbound sample(Tick now) {
        advance(now);
        if (sequence_ == UINT64_MAX) return {};
        sample_.body = wire::Telemetry{++sequence_, decoder_.session(), decoder_.demand(),
            motor() ? wire::Motion::moving : wire::Motion::stationary, decoder_.tripped(), decoder_.functions()};
        return sample_;
    }

    void advance(Tick now) {
        decoder_.advance(now);
        motion_.advance(now, decoder_.demand(), decoder_.inhibited());
    }

    Outbound input(std::string_view line, Tick now) {
        advance(now);
        if (line == "offer") return decoder_.authorize(peer_, now);
        if (line == "stop") decoder_.inhibit();
        if (line == "trip") decoder_.trip();
        if (line == "clear") decoder_.clear_trip();
        advance(now);
        return {};
    }

    template<class Mac>
    Outbound receive(const Record& r, Mac& mac, const pairing::Address& source,
                     const Frame& f, Tick now) {
        advance(now);
        const auto m = open(r, mac, source, f);
        if (!m) return {};
        const auto motion = motor() ? wire::Motion::moving : wire::Motion::stationary;
        auto reply = decoder_.receive(*m, peer_, now, motion);
        advance(now);
        return reply;
    }

    bool configure(const control::FunctionProfile& profile, const control::OutputMap& routes = control::identity,
                   const control::Effects& effects = {}) {
        return decoder_.configure(profile, routes, effects);
    }

    control::Levels levels() const { return decoder_.levels(); }
    std::uint8_t outputs() const { return decoder_.outputs(); }
    bool performance(simulation::Performance settings) {
        return inhibited() && motion_.configure(settings);
    }
    int limit() const { return motion_.limit(); }
    int demand() const { return decoder_.demand(); }
    int motor() const { return motion_.speed(); }
    bool inhibited() const { return decoder_.inhibited(); }
    bool tripped() const { return decoder_.tripped(); }
private:
    control::Decoder decoder_;
    control::Peer peer_;
    wire::Message sample_{};
    Tick sequence_{};
    simulation::Motion motion_;
};

class Cab {
public:
    // A new persisted epoch reserves 2^32 IDs. Do not cross that range.
    explicit Cab(const Record& r, std::uint32_t epoch)
        : local_(name(r.local)), peer_(name(r.peer)), base_(Tick{epoch} << 32),
          serial_(base_) {}

    void advance(Tick now) {
        if (throttle_) throttle_->advance(now);
        if (offer_ && now - offered_ >= window) offer_.reset();
    }

    template<class Mac>
    bool receive(const Record& r, Mac& mac, const pairing::Address& source,
                 const Frame& f, Tick now) {
        advance(now);
        const auto m = open(r, mac, source, f);
        if (!m) return false;
        if (const auto* sample = std::get_if<wire::Telemetry>(&m->body)) {
            if (m->boot > boot_) {
                // A newer authenticated incarnation invalidates the old view.
                // Only an explicit offer can bind a cab to the new boot.
                floor_ = std::max(floor_, m->boot);
                offer_.reset();
                if (throttle_) throttle_->reset();
                return false;
            }
            if (m->boot != boot_ || boot_ < floor_ || sample->sequence <= last_.sequence)
                return false;
            last_ = *sample;
            received_ = now;
            return true;
        }
        if (const auto* offer = std::get_if<wire::Offer>(&m->body)) {
            if (m->boot < floor_ || m->boot < boot_ || (m->boot == boot_ && offer->ticket <= highest_))
                return false;
            // Only a new local decoder authorization can generate a later offer.
            if (m->boot != boot_) {
                boot_ = m->boot;
                last_ = {};
                throttle_.emplace(local_, peer_, boot_, window, serial_);
            } else {
                throttle_->reset();
            }
            highest_ = offer->ticket;
            offered_ = now;
            offer_ = m;
            return true;
        }
        return throttle_ && throttle_->acknowledge(*m, peer_, now);
    }

    // A host button event represents one press and release. The radio cab
    // retains the session, offer and request counter across panel samples.
    Outbound press(throttle::Inputs inputs, Tick now, unsigned step = 25, int limit = 1000) {
        advance(now);
        if (!can_send(inputs.stop)) return {};
        struct VirtualBoard final : throttle::Board {
            throttle::Inputs event{};
            bool sample(throttle::Inputs& in) noexcept override { in = event; return true; }
            // The host display reads the radio state after reply processing.
            void render(const throttle::Screen&) noexcept override {}
        } board;
        board.event = inputs;
        throttle::Panel panel{board, *throttle_, step, limit};
        auto packet = panel.poll(now, offer_, peer_);
        if (inputs.stop || inputs.claim) offer_.reset();
        serial_ = throttle_->last_request_id();
        return packet;
    }

    Outbound input(std::string_view line, Tick now) {
        advance(now);
        const bool stop = line == "stop";
        if (!can_send(stop)) return {};
        Outbound packet;
        if (stop) {
            offer_.reset();
            packet = throttle_->stop(now);
        } else if (line == "claim" && offer_) {
            packet = throttle_->claim(*offer_, peer_, now);
            offer_.reset();
        } else if (line == "keep") {
            packet = throttle_->heartbeat(now);
        } else if (line.size() == 6 && line.substr(0, 3) == "fn " &&
                   line[3] >= '0' && line[3] <= '7' && line[4] == ' ' &&
                   (line[5] == '0' || line[5] == '1')) {
            packet = throttle_->function(line[3] - '0' + 8 * (line[5] - '0'), now);
        } else if (line.substr(0, 6) == "drive ") {
            auto digits = line.substr(6);
            const bool negative = digits.substr(0, 1) == "-";
            if (negative) digits.remove_prefix(1);
            if (digits.empty() || digits.size() > 4) return {};
            int value = 0;
            for (char c : digits) {
                if (c < '0' || c > '9') return {};
                value = value * 10 + (c - '0');
            }
            packet = throttle_->drive(negative ? -value : value, now);
        }
        serial_ = throttle_->last_request_id();
        return packet;
    }

    // A host peer can know the current decoder boot without owning a grant.
    // Seed only its stop path. No ticket or offer is created.
    Outbound stopAtBoot(Tick boot, Tick now) {
        if (boot > boot_) {
            boot_ = boot;
            throttle_.emplace(local_, peer_, boot_, window, serial_);
            offer_.reset();
        }
        return input("stop", now);
    }

    Tick boot() const { return boot_; }
    const wire::Telemetry* telemetry(Tick now) const {
        if (!last_.sequence || boot_ < floor_ || now - received_ >= sample_timeout)
            return nullptr;
        return &last_;
    }

    bool offered() const { return offer_.has_value(); }
    Display display() const { return throttle_ ? throttle_->display() : Display::inhibited; }
    int acknowledged() const { return throttle_ ? throttle_->acknowledged_demand() : 0; }
private:
    bool can_send(bool stop) {
        if (!throttle_ || !base_) return false;
        if (serial_ - base_ >= UINT32_MAX - (stop ? 0u : 1u)) {
            throttle_->reset();
            offer_.reset();
            return false;
        }
        return true;
    }
    std::string_view local_, peer_;
    Tick base_, serial_, boot_{}, highest_{}, offered_{};
    std::optional<control::Throttle> throttle_;
    wire::Telemetry last_{};
    Tick received_{}, floor_{};
    Outbound offer_;
};
}  // namespace railruntime::wireless
