// SPDX-License-Identifier: GPL-3.0-only
// Repeatable host radio trials. All time is virtual, in milliseconds.
#include "fixture.hpp"
#include <optional>
#include <charconv>
#include <cstdio>
#include <map>
#include <random>

namespace {
using namespace railruntime::simulation;
using namespace railruntime::wire;
using Seed = std::uint32_t;
constexpr Tick step = 250;
struct Traffic {
    unsigned lost{}, duplicated{}, reordered{}, delivered{};
};

struct Flight {
    Packet bytes;
    bool command;
    unsigned serial;
};

// Start each trial moving. No further offers until the queue is drained.
// Track the sole live ticket and its original issue time independently of replies.
struct Trial {
    Seed seed;
    Traffic& stats;
    std::mt19937 random{seed};
    Bench bench{};
    std::optional<SimulatedDecoder> decoder{std::in_place, bench.d, 1};
    std::optional<Cab> cab{std::in_place, bench.t, 1};
    std::multimap<Tick, Flight> queue{};
    unsigned serial{}, latest[2]{};
    Tick now{}, boot{1}, ticket{3}, issued{}, deadline{window};
    int expected{300};
    bool trip{};

    void check(bool ok, const char* reason) const {
        if (ok) return;
        std::fprintf(stderr, "seed=%u time=%llu ms: %s (expected=%d actual=%d)\n",
                     seed, static_cast<unsigned long long>(now), reason, expected,
                     decoder->motor());
        std::exit(1);
    }

    void verify() const {
        check(decoder->motor() == expected, "unexpected demand");
        check(decoder->inhibited() == !ticket, "authority mismatch");
        check(decoder->tripped() == trip, "fault latch mismatch");
    }

    void inhibit() {
        ticket = 0;
        expected = 0;
    }

    void transmit(const Outbound& message, bool command = false) {
        if (!message) return;
        if (random() % 10 == 0) {
            ++stats.lost;
            return;
        }
        Flight f{bench.packet(message, command), command, ++serial};
        auto schedule = [&] {
            // Most deliveries are prompt. Some outlive the supervision window.
            const auto slots = random() % 6 == 0 ? 52u : 3u;
            queue.emplace(now + step * (1 + random() % slots), f);
        };
        schedule();
        if (random() % 4 == 0) {
            ++stats.duplicated;
            schedule();
        }
    }

    void receive(const Flight& f) {
        auto& high = latest[f.command];
        if (f.serial < high) ++stats.reordered;
        high = std::max(high, f.serial);
        ++stats.delivered;
        auto& b = bench;
        if (!f.command) {
            cab->receive(b.t, b.tm, b.engine.mac, f.bytes, now);
            return;
        }
        const auto message = open(b.d, b.dm, b.throttle.mac, f.bytes);
        check(message.has_value(), "invalid fixture packet");
        const auto c = std::get<Command>(message->body);
        if (message->boot == boot) {
            if (c.operation == Operation::stop) inhibit();
            else if (ticket && c.ticket == ticket) {
                if (c.operation == Operation::drive) expected = c.demand;
                deadline = issued + window;
                issued = now;
                ++ticket;
            }
        }
        transmit(decoder->receive(b.d, b.dm, b.throttle.mac, f.bytes, now));
    }

    void interrupt() {
        switch (random() % 4) {
            case 0:
                decoder->input("stop", now);
                break;
            case 1:
                decoder->input("trip", now);
                trip = true;
                break;
            case 2:
                decoder.emplace(bench.d, ++boot);
                break;
            default:
                // A cab reboot cannot instantly invalidate packets already in flight.
                cab.emplace(bench.t, 2);
                check(!cab->input("drive 400", now), "cab retained authority");
                return;
        }
        inhibit();
    }

    // Fault-free setup and recovery, still passing through the signed wire format.
    void direct(const Outbound& m, Tick at) {
        check(m.has_value(), "missing direct response");
        cab->receive(bench.t, bench.tm, bench.engine.mac, bench.packet(m, false), at);
    }

    Packet send(std::string_view line, Tick at) {
        const auto m = cab->input(line, at);
        check(m.has_value(), "missing direct request");
        const auto packet = bench.packet(m, true);
        direct(decoder->receive(bench.d, bench.dm, bench.throttle.mac, packet, at), at);
        return packet;
    }

    void run() {
        direct(decoder->input("offer", 0), 0);
        send("claim", 0);
        const auto original = send("drive 300", 0);
        verify();
        const Tick fault = step * (3 + random() % 24);
        constexpr Tick duration = 8000;
        for (now = step; now <= duration || !queue.empty(); now += step) {
            decoder->advance(now);
            cab->advance(now);
            if (now >= deadline) inhibit();
            verify();
            if (now == fault) interrupt();
            verify();
            while (!queue.empty() && queue.begin()->first <= now) {
                receive(queue.begin()->second);
                queue.erase(queue.begin());
                verify();
            }
            if (now > duration) continue;
            if (now % sample_interval == 0) transmit(decoder->sample(now));
            const auto choice = random() % 25;
            transmit(cab->input(choice == 0 ? "stop" : choice < 7 ? "keep" :
                                    choice < 15 ? "drive 0" : "drive 750", now), true);
            verify();
        }
        now += window;
        decoder->advance(now);
        cab->advance(now);
        inhibit();
        verify();
        decoder->input("clear", now);
        direct(decoder->input("offer", now), now);
        send("claim", now);
        check(!decoder->inhibited() && !decoder->motor(), "unsafe recovery");
        // A decoder reboot can reuse ticket numbers under a new boot ID.
        decoder->receive(bench.d, bench.dm, bench.throttle.mac, original, now);
        check(!decoder->motor() && !decoder->inhibited(), "old drive affected new session");
        send("drive 100", now);
        check(decoder->motor() == 100, "fresh drive failed");
    }
};

bool number(std::string_view text, Seed& value) {
    const auto end = text.data() + text.size();
    const auto parsed = std::from_chars(text.data(), end, value);
    return parsed.ec == std::errc{} && parsed.ptr == end;
}
}  // namespace

int main(int argc, char** argv) {
    Seed first = 1, count = 2000;
    if (argc > 3 || (argc >= 2 && !number(argv[1], first)) ||
        (argc == 3 && !number(argv[2], count)) || !count || count > 1000000 ||
        count - 1 > UINT32_MAX - first) {
        std::fputs("usage: stress [first-seed [count (1..1000000)]]\n", stderr);
        return 2;
    }
    Traffic stats;
    for (Seed i = 0; i < count; ++i) Trial{first + i, stats}.run();
    std::printf("sessions=%u first=%u delivered=%u lost=%u duplicated=%u reordered=%u\n",
                count, first, stats.delivered, stats.lost, stats.duplicated, stats.reordered);
}
