// SPDX-License-Identifier: GPL-3.0-only
// Host-only test driver. Only wire.cpp and wire.hpp belong on a device.
#include "wire.hpp"

#include <array>
#include <cassert>
#include <cstdio>
#include <cstring>

using namespace railruntime::wire;
using Buffer = std::array<std::uint8_t, max_size + 1>;

void print_frame(const Message& m) {
    Buffer bytes{};
    const auto size = encode(m, bytes.data(), max_size);
    assert(size && size <= max_size);
    for (std::size_t i = 0; i < size; ++i)
        std::printf("%02x", static_cast<unsigned>(bytes[i]));
    std::puts("");
}

void examples() {
    const Command claim{Operation::claim, 1, 0, 1, 0};
    const Command drive{Operation::drive, 2, 1, 2, -250};
    print_frame({"77", "A", 1, Offer{1}});
    print_frame({"A", "77", 1, claim});
    print_frame({"77", "A", 1, Reply{claim, 1, Result::accepted, 1, 2, 0}});
    print_frame({"A", "77", 1, drive});
    print_frame({"77", "A", 1, Reply{drive, 1, Result::accepted, 1, 3, -250}});
    print_frame({"77", "A", 1, Reply{drive, 1, Result::ticket, 1, 0, -250}});
    print_frame({"A", "77", 1, Command{Operation::heartbeat, 3, 1, 3, 0}});
    print_frame({"A", "77", 1, Command{Operation::stop, 4, 0, 0, 0}});
    print_frame({"77", "A", 1, Telemetry{1, 1, -250, Motion::unknown, false}});
    print_frame({"77", "A", 1, Telemetry{2, 0, 0, Motion::moving, true}});
    const Command lamp{Operation::function, 5, 1, 4, 8};
    print_frame({"A", "77", 1, lamp});
    print_frame({"77", "A", 1, Reply{lamp, 1, Result::accepted, 1, 5, -250}});
    print_frame({"77", "A", 1, Telemetry{3, 1, -250, Motion::unknown, false, 1}});
}

void buffer_checks() {
    Buffer bytes{};
    bytes.fill(0xab);
    const Buffer original = bytes;
    Message m{"0123456789AB", "x", UINT64_MAX,
              Command{Operation::drive, UINT64_MAX, 1, 2, -1000}};
    assert(!encode(m, nullptr, max_size));
    assert(!decode(nullptr, 62, m));
    for (std::size_t n = 0; n < 62; ++n) assert(!encode(m, bytes.data(), n));
    assert(bytes == original);
    assert(encode(m, bytes.data(), 62) == 62);
    assert(bytes[62] == 0xab);
    Message copy{};
    assert(decode(bytes.data(), 62, copy));
    assert(std::strcmp(copy.sender, m.sender) == 0 && copy.boot == UINT64_MAX);
    const auto* c = std::get_if<Command>(&copy.body);
    assert(c && c->request_id == UINT64_MAX && c->demand == -1000);
    bytes = original;
    m.sender[12] = 'Z';
    assert(!encode(m, bytes.data(), bytes.size()));
    m.sender[12] = 0;
    m.body = Telemetry{1, 1, 0, Motion::unknown, true};
    assert(!encode(m, bytes.data(), bytes.size()));
    m.body = Command{Operation::drive, 1, 1, 1, 1001};
    assert(!encode(m, bytes.data(), bytes.size()));
    assert(bytes == original);
}

int main() {
    buffer_checks();
    examples();
    // Read one byte of length followed by that many raw bytes per case.
    for (int n; (n = std::getchar()) != EOF;) {
        const auto size = static_cast<std::size_t>(n);
        Buffer input{};
        if (size > input.size() || std::fread(input.data(), 1, size, stdin) != size)
            return 1;
        Message m{"before", "test", 123, Offer{456}};
        if (decode(input.data(), size, m)) {
            print_frame(m);
        } else {
            assert(m.boot == 123 && std::strcmp(m.sender, "before") == 0);
            const auto* o = std::get_if<Offer>(&m.body);
            assert(o && o->ticket == 456);
            std::puts("-");
        }
    }
    return std::ferror(stdin) ? 1 : 0;
}
