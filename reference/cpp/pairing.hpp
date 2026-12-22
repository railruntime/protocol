// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "discovery.hpp"
#include <algorithm>

namespace railruntime::pairing {
using discovery::Role;
using discovery::Address;
using Id = std::array<char, 12>;
using Nonce = std::array<std::uint8_t, 16>;
using Keys = std::array<std::uint8_t, 64>;  // PMK, LMK, independent proof key
using Frame = std::array<std::uint8_t, 76>;
constexpr std::size_t signed_size = 44;

struct Identity {
    Role role{};
    Id id{};
    Address mac{};
};

// All fields are byte arrays or one-byte values. No native integers in storage.
struct Record {
    std::uint8_t version{1};
    Identity local{}, peer{};
    Keys keys{};
    bool paired() const { return peer.role != Role{}; }
    void forget() { peer = {}; keys = {}; }
};
static_assert(sizeof(Record) == 103);

inline bool valid(const Identity& device) {
    return (device.role == Role::decoder || device.role == Role::throttle) &&
           discovery::valid_id({device.id.data(), device.id.size()}) &&
           device.mac != Address{} && !(device.mac[0] & 1);
}

inline bool valid(const Record& r, Role role, const Address& local) {
    if (r.version != 1 || !valid(r.local) || role != r.local.role || local != r.local.mac)
        return false;
    if (!r.paired())
        return r.peer.id == Id{} && r.peer.mac == Address{} && r.keys == Keys{};
    if (!valid(r.peer) || r.peer.role == role || r.peer.id == r.local.id ||
        r.peer.mac == local) return false;
    for (unsigned i : {0u, 16u, 32u}) {
        const auto end = i == 32 ? 64 : i + 16;
        if (std::all_of(r.keys.begin() + i, r.keys.begin() + end,
                        [](auto b) { return b == 0; })) return false;
    }
    return true;
}

// The store commits one complete record. Publish it in memory only after success.
template<class Store>
bool bind(Store& store, Record& current, const Identity& peer, const Keys& keys) {
    if (current.paired()) return false;
    Record candidate{1, current.local, peer, keys};
    if (!candidate.paired() || !valid(candidate, current.local.role, current.local.mac) ||
        !store.save(candidate)) return false;
    current = candidate;
    return true;
}

inline int digit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return 10 + c - 'a';
    return -1;
}

template<class Bytes>
bool unhex(const char* input, Bytes& bytes) {
    for (auto& b : bytes) {
        int hi = digit(*input++);
        int lo = digit(*input++);
        if (hi < 0 || lo < 0) return false;
        b = static_cast<std::uint8_t>(hi * 16 + lo);
    }
    return true;
}

enum class Change { rejected, saved, storage_error };

template<class Store>
Change provision(Store& store, Record& r, std::string_view line) {
    const std::string_view id(r.local.id.data(), 12);
    if (line.size() == 20 && line.substr(0, 8) == "RR DROP " && line.substr(8) == id) {
        r.forget();
        return store.save(r) ? Change::saved : Change::storage_error;
    }
    if (line.size() != 172 || line.substr(0, 8) != "RR BIND " ||
        line.substr(8, 12) != id || r.paired()) return Change::rejected;
    Identity peer{};
    peer.role = r.local.role == Role::decoder ? Role::throttle : Role::decoder;
    std::memcpy(peer.id.data(), line.data() + 20, 12);
    Keys keys{};
    if (!unhex(line.data() + 32, peer.mac) || !unhex(line.data() + 44, keys) ||
        !valid(Record{1, r.local, peer, keys}, r.local.role, r.local.mac))
        return Change::rejected;
    return bind(store, r, peer, keys) ? Change::saved : Change::storage_error;
}

enum class Event { ignored, respond, verified };

// One fresh local challenge at a time. Receiving a challenge never proves liveness.
class Probe {
    Nonce nonce_{};
    std::uint64_t issued_{}, verified_{};
    bool pending_{}, live_{};

    static Frame packet(const Record& r, std::uint8_t kind, const Nonce& nonce) {
        Frame frame{0x52, 0x50, 1, kind};
        std::memcpy(frame.data() + 4, r.local.id.data(), 12);
        std::memcpy(frame.data() + 16, r.peer.id.data(), 12);
        std::memcpy(frame.data() + 28, nonce.data(), nonce.size());
        return frame;
    }

public:
    bool live(std::uint64_t now) const { return live_ && now - verified_ < 5000; }
    void clear() { *this = Probe{}; }

    template<class Mac>
    bool challenge(const Record& r, Mac& mac, Nonce nonce, std::uint64_t now, Frame& out) {
        pending_ = false;
        if (!r.paired() || nonce == Nonce{}) return false;
        out = packet(r, 1, nonce);
        if (!mac.sign(out)) return false;
        issued_ = now;
        nonce_ = nonce;
        pending_ = true;
        return true;
    }

    template<class Mac>
    Event receive(const Record& r, Mac& mac, const Address& from, const Frame& f,
                  std::uint64_t now, Frame& out) {
        if (!r.paired() || from != r.peer.mac || f[0] != 0x52 || f[1] != 0x50 ||
            f[2] != 1 || (f[3] != 1 && f[3] != 2) ||
            std::memcmp(f.data() + 4, r.peer.id.data(), 12) ||
            std::memcmp(f.data() + 16, r.local.id.data(), 12) || !mac.verify(f))
            return Event::ignored;
        Nonce nonce{};
        std::memcpy(nonce.data(), f.data() + 28, nonce.size());
        if (f[3] == 1) {
            out = packet(r, 2, nonce);
            return mac.sign(out) ? Event::respond : Event::ignored;
        }
        if (!pending_ || now - issued_ >= 2000 || nonce != nonce_) return Event::ignored;
        pending_ = false;
        live_ = true;
        verified_ = now;
        return Event::verified;
    }
};
}  // namespace railruntime::pairing
