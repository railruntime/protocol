// SPDX-License-Identifier: GPL-3.0-only
#include "pairing.hpp"
#include <openssl/hmac.h>
#include <cassert>
#include <string>

using namespace railruntime::pairing;

struct Store {
    Record disk{};
    bool writable{true};
    bool save(const Record& record) {
        if (writable) disk = record;
        return writable;
    }
};

struct HostMac {
    Keys keys;
    bool sign(Frame& f) const {
        unsigned length{};
        return HMAC(EVP_sha256(), keys.data() + 32, 32, f.data(), signed_size,
                    f.data() + signed_size, &length) && length == 32;
    }
    bool verify(Frame f) const {
        const Frame original = f;
        return sign(f) && CRYPTO_memcmp(f.data() + signed_size,
                                       original.data() + signed_size, 32) == 0;
    }
};

Record blank(Role role, const char* id, Address mac) {
    Record r{};
    r.local.role = role;
    r.local.mac = mac;
    std::memcpy(r.local.id.data(), id, 12);
    return r;
}

int main() {
    const Address a{2,0x12,0x34,0x56,0x78,0x90}, b{2,0x12,0x34,0x56,0x78,0x91};
    Record decoder = blank(Role::decoder, "ABCDEFGHIJKL", a);
    Record throttle = blank(Role::throttle, "MNOPQRSTUVWX", b);
    Store left{decoder}, right{throttle};
    const std::string keys = std::string(32, '1') + std::string(32, '2') + std::string(64, '3');
    const std::string first = "RR BIND ABCDEFGHIJKLMNOPQRSTUVWX021234567891" + keys;
    const std::string second = "RR BIND MNOPQRSTUVWXABCDEFGHIJKL021234567890" + keys;
    assert(valid(decoder, Role::decoder, a));
    assert(!valid(decoder, Role::throttle, a));
    assert(!valid(decoder, Role::decoder, b));
    for (const auto& line : {first.substr(1), second, first + "0", first.substr(0,171) + "z",
                             first.substr(0,44) + std::string(128,'0')})
        assert(provision(left, decoder, line) == Change::rejected);
    assert(!decoder.paired());
    left.writable = false;
    assert(provision(left, decoder, first) == Change::storage_error);
    assert(!decoder.paired() && !left.disk.paired());
    left.writable = true;
    assert(provision(left, decoder, first) == Change::saved);
    assert(provision(left, decoder, first) == Change::rejected);
    assert(provision(right, throttle, second) == Change::saved);
    decoder = left.disk;
    throttle = right.disk;
    assert(valid(decoder, Role::decoder, a) && valid(throttle, Role::throttle, b));
    assert(decoder.peer.id == throttle.local.id && throttle.peer.id == decoder.local.id);
    HostMac dm{decoder.keys}, tm{throttle.keys}, wrong{};
    Probe d, t;
    Frame request{}, response{}, out{};
    assert(!d.live(0) && !t.live(0));
    assert(d.challenge(decoder, dm, Nonce{1}, 0, request));
    assert(t.receive(throttle, wrong, a, request, 1, out) == Event::ignored);
    assert(t.receive(throttle, tm, b, request, 1, out) == Event::ignored);
    assert(t.receive(throttle, tm, a, request, 1, response) == Event::respond);
    assert(!t.live(1));
    for (unsigned i = 0; i < response.size(); ++i) {
        Frame damaged = response;
        damaged[i] ^= 1;
        assert(d.receive(decoder, dm, b, damaged, 2, out) == Event::ignored);
    }
    assert(d.receive(decoder, dm, b, response, 3, out) == Event::verified);
    assert(d.receive(decoder, dm, b, response, 4, out) == Event::ignored);
    assert(d.live(5002) && !d.live(5003));
    assert(d.challenge(decoder, dm, Nonce{2}, 5100, request));
    assert(d.receive(decoder, dm, b, response, 5101, out) == Event::ignored);
    assert(t.receive(throttle, tm, a, request, 5102, response) == Event::respond);
    assert(d.receive(decoder, dm, b, response, 7100, out) == Event::ignored);
    assert(t.challenge(throttle, tm, Nonce{3}, 7200, request));
    assert(d.receive(decoder, dm, b, request, 7201, response) == Event::respond);
    assert(t.receive(throttle, tm, a, response, 7202, out) == Event::verified);
    assert(provision(right, throttle, "RR DROP ABCDEFGHIJKL") == Change::rejected);
    assert(provision(right, throttle, "RR DROP MNOPQRSTUVWX") == Change::saved);
    t.clear();
    assert(!t.live(7203) && !right.disk.paired() && right.disk.keys == Keys{});
    assert(right.disk.local.id == decoder.peer.id);
    assert(!t.challenge(throttle, tm, Nonce{4}, 7204, out));
    assert(t.receive(throttle, tm, a, request, 7205, out) == Event::ignored);
    left.writable = false;
    assert(provision(left, decoder, "RR DROP ABCDEFGHIJKL") == Change::storage_error);
    assert(!decoder.paired() && left.disk.paired());
}
