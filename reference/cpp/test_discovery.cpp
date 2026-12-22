// SPDX-License-Identifier: GPL-3.0-only
#include "discovery.hpp"
#include <cassert>

using namespace railruntime::discovery;

constexpr Address a{2, 0, 0, 0, 0, 1}, b{2, 0, 0, 0, 0, 2};
struct Radio {
    Address registered{};
    bool fail_add{}, fail_remove{};
    bool add(const Address& address) {
        assert(registered == Address{});
        if (fail_add) return false;
        registered = address;
        return true;
    }
    bool remove(const Address& address) {
        assert(address == registered);
        if (fail_remove) return false;
        registered = {};
        return true;
    }
};

Frame packet(const char* id, Role role, std::uint32_t seq, bool echo = false) {
    Frame frame{};
    assert(encode(id, role, seq, echo, frame));
    return frame;
}

void fields() {
    const Frame expected{0x52,0x44,1,1,1,'7','7',0,0,0,0,0,0,0,0,0,0,1,2,3,4};
    assert(packet("77", Role::decoder, 0x01020304) == expected);
    Advertisement parsed{};
    assert(decode(expected, parsed) && parsed.sequence == 0x01020304);
    assert(decode(packet("abcdefghijkl", Role::throttle, UINT32_MAX, true), parsed));
    assert(parsed.echo && parsed.sequence == UINT32_MAX);
    Frame frame{};
    assert(!encode("", Role::decoder, 1, false, frame));
    assert(!encode("name too long", Role::decoder, 1, false, frame));
    assert(!encode("A", Role::decoder, 0, false, frame));
    for (unsigned index : {0u, 1u, 2u, 3u, 4u, 5u, 9u}) {
        auto bad = expected;
        bad[index] = 0xff;
        assert(!decode(bad, parsed));
    }
    auto malformed = expected;
    malformed[8] = 'a';  // nonzero byte following NUL padding
    assert(!decode(malformed, parsed));
}

void exchange() {
    Listener decoder(Role::decoder, "throttle-1");
    Listener throttle(Role::throttle, "decoder-1");
    Radio left, right;
    auto d = packet("decoder-1", Role::decoder, 2);
    auto t = packet("throttle-1", Role::throttle, 3);
    auto echo = packet("throttle-1", Role::throttle, 2, true);
    assert(decoder.receive(left, b, false, echo, 0, 2) == Event::ignored);
    assert(throttle.receive(right, a, true, d, 0, 3) == Event::found);
    assert(decoder.receive(left, b, true, t, 1, 2) == Event::found);
    assert(left.registered == b && right.registered == a);
    assert(decoder.receive(left, b, false, echo, 2, 2) == Event::echo);
    assert(decoder.receive(left, b, false, echo, 3, 2) == Event::ignored);
    assert(decoder.receive(left, b, false, echo, 4, 3) == Event::ignored);
    assert(decoder.receive(left, b, true, t, 100, 3) == Event::ignored);
    auto next = packet("throttle-1", Role::throttle, 4);
    assert(decoder.receive(left, b, true, next, 1100, 3) == Event::refreshed);
    assert(decoder.receive(left, a, true, next, 2000, 3) == Event::conflict);
    assert(decoder.receive(left, b, true, t, 3000, 3) == Event::ignored);
    assert(decoder.expire(left, 6099) == Event::ignored);
    assert(decoder.expire(left, 6100) == Event::expired);
    assert(left.registered == Address{});
    assert(decoder.receive(left, a, true, t, 6200, 4) == Event::found);
}

void failures() {
    Listener listener(Role::throttle, "77");
    Radio radio;
    auto hello = packet("77", Role::decoder, 1);
    assert(listener.receive(radio, a, false, hello, 0, 1) == Event::ignored);
    assert(listener.receive(radio, {}, true, hello, 0, 1) == Event::ignored);
    assert(listener.receive(radio, Address{1}, true, hello, 0, 1) == Event::ignored);
    for (auto invalid : {packet("77", Role::throttle, 1), packet("78", Role::decoder, 1),
                         packet("77", Role::decoder, 1, true), Frame{}})
        assert(listener.receive(radio, a, true, invalid, 0, 1) == Event::ignored);
    radio.fail_add = true;
    assert(listener.receive(radio, a, true, hello, 0, 1) == Event::failed);
    radio.fail_add = false;
    assert(listener.receive(radio, b, true, hello, 1, 1) == Event::found);
    radio.fail_remove = true;
    assert(listener.expire(radio, 5001) == Event::failed);
    assert(radio.registered == b);
    radio.fail_remove = false;
    assert(listener.expire(radio, 5002) == Event::expired);
}

int main() {
    fields();
    exchange();
    failures();
}
