// SPDX-License-Identifier: GPL-3.0-only
#include "control.hpp"
#include <cassert>

using namespace railruntime::wire;
using namespace railruntime::control;

constexpr Peer a{"A", true, true}, b{"B", true, true};

// Every delivered offer, command and reply crosses the byte boundary.
Message deliver(Outbound m) {
    assert(m);
    std::uint8_t buffer[max_size]{};
    const auto n = encode(*m, buffer, sizeof buffer);
    Message received{};
    assert(n && decode(buffer, n, received));
    return received;
}

Result result(const Message& m) {
    const auto* reply = std::get_if<Reply>(&m.body);
    assert(reply);
    return reply->result;
}

struct Layout {
    Decoder d{"77", 1, 10};
    Throttle t{"A", "77", 1, 10, 0};
    Message offer = deliver(d.authorize(a, 0));
    Message claim = deliver(t.claim(offer, "77", 0));
    Message drive{};

    Layout() {
        assert(d.inhibited() && !t.drive(250, 0));
        accept(claim, 1);
        assert(!d.inhibited() && !d.demand() && d.deadline() == 10);
        drive = deliver(t.drive(250, 2));
        accept(drive, 3, Motion::stationary);
        assert(d.demand() == 250 && d.deadline() == 11);
    }

    void accept(const Message& cmd, Tick tick, Motion feedback = Motion::unknown) {
        const auto reply = deliver(d.receive(cmd, a, tick, feedback));
        assert(result(reply) == Result::accepted);
        assert(t.acknowledge(reply, "77", tick));
        assert(t.acknowledged_demand() == d.demand());
    }

    void inhibited() const {
        assert(d.inhibited() && !d.demand() && !d.deadline());
    }
};

void reboot() {  // S1
    Layout l;
    auto cmd = deliver(l.t.drive(600, 4));
    Decoder next{"77", 2, 10};
    assert(next.authorize(a, 0));
    assert(result(deliver(next.receive(l.claim, a, 1))) == Result::boot);
    auto reply = deliver(next.receive(cmd, a, 2));
    assert(result(reply) == Result::boot && next.inhibited());
    assert(!l.t.acknowledge(reply, "77", 5));
    assert(l.t.display() == Display::stale && !l.t.heartbeat(6));
}

void lost_ack() {  // S2
    Layout l;
    const auto cmd = deliver(l.t.drive(300, 4));
    const auto ack = deliver(l.d.receive(cmd, a, 4));
    assert(l.t.display() == Display::uncertain && !l.t.heartbeat(5));
    assert(result(deliver(l.d.receive(cmd, a, 6))) == Result::ticket);
    assert(l.d.deadline() == 13 && l.d.demand() == 300);
    assert(!l.t.acknowledge(ack, "B", 6));
    assert(l.t.acknowledge(ack, "77", 7));
    assert(l.t.acknowledged_demand() == 300);
    assert(!l.t.acknowledge(ack, "77", 8));
}

void reorder() {  // S3
    Layout l;
    l.accept(deliver(l.t.drive(0, 4)), 4);
    assert(result(deliver(l.d.receive(l.drive, a, 5))) == Result::ticket);
    assert(!l.d.demand() && l.d.deadline() == 13);
}

void competition() {  // S4
    Layout l;
    auto cmd = deliver(l.t.drive(500, 4));
    assert(!l.d.receive(cmd, b, 4));
    cmd.sender[0] = 'B';
    assert(result(deliver(l.d.receive(deliver(cmd), b, 5))) == Result::session);
    assert(!l.d.authorize(b, 5));
    assert(l.d.demand() == 250 && l.d.deadline() == 11);
    Throttle other{"B", "77", 1, 10, 0};
    auto stop = deliver(other.stop(5));
    assert(!l.d.receive(stop, {"B", true, false}, 6));
    assert(l.d.demand() == 250);
    assert(result(deliver(l.d.receive(stop, {"B", false, true}, 7))) == Result::accepted);
    l.inhibited();
}

void stop_preempts() {  // S5
    Layout l;
    auto pending = deliver(l.t.drive(750, 4));
    auto stop = deliver(l.t.stop(5));
    auto ack = deliver(l.d.receive(stop, a, 5));
    l.inhibited();
    assert(result(deliver(l.d.receive(pending, a, 6))) == Result::ticket);
    assert(!l.t.drive(100, 6));
    auto retry = deliver(l.t.stop(6));
    assert(!l.t.acknowledge(ack, "77", 7));
    l.accept(retry, 7);
    assert(l.t.display() == Display::inhibited);
    l.inhibited();
}

void recovery() {  // S6
    Layout l;
    auto beat = deliver(l.t.heartbeat(4));
    l.d.advance(11);
    l.inhibited();
    assert(result(deliver(l.d.receive(beat, a, 12))) == Result::ticket);
    l.t.reset();
    assert(!l.t.claim(l.offer, "77", 12));
    auto offer = deliver(l.d.authorize(a, 12));
    assert(!l.t.claim(offer, "B", 12));
    l.accept(deliver(l.t.claim(offer, "77", 12)), 13);
    assert(!l.d.demand() && l.d.session() != 1);
    assert(result(deliver(l.d.receive(beat, a, 14))) == Result::ticket);
    l.accept(deliver(l.t.drive(120, 14)), 15, Motion::stationary);
}

void expiry() {  // S7
    Layout l;
    auto beat = deliver(l.t.heartbeat(4));
    std::uint8_t bytes[max_size]{};
    auto n = encode(beat, bytes, sizeof bytes);
    bytes[2] = 2;
    Message ignored{};
    assert(n && !decode(bytes, n, ignored));
    assert(result(deliver(l.d.receive(beat, a, 11))) == Result::ticket);
    assert(result(deliver(l.d.receive(beat, a, 12))) == Result::ticket);
    l.inhibited();
}

void throttle_reset() {  // S8
    Layout l;
    auto cmd = deliver(l.t.drive(800, 4));
    auto ack = deliver(l.d.receive(cmd, a, 4));
    l.t.reset();
    assert(!l.t.acknowledge(ack, "77", 5));
    assert(!l.t.acknowledged_demand() && !l.t.drive(800, 6));
    assert(l.t.last_request_id() == 3);
    l.d.advance(13);
    l.inhibited();
}

void lost_stop() {  // S9, worked trace in CONTROL.md
    Layout l;
    auto beat = deliver(l.t.heartbeat(4));
    assert(l.t.stop(5));  // dropped
    auto ack = deliver(l.d.receive(beat, a, 10));
    assert(result(ack) == Result::accepted && l.d.deadline() == 13);
    assert(!l.t.acknowledge(ack, "77", 10));
    assert(l.t.display() == Display::uncertain && !l.t.heartbeat(11));
    l.d.advance(13);
    l.inhibited();
    l.t.advance(15);
    assert(l.t.display() == Display::stale);
}

void direction_and_trip() {
    Layout l;
    auto reverse = deliver(l.t.drive(-100, 4));
    auto denial = deliver(l.d.receive(reverse, a, 4, Motion::stationary));
    assert(result(denial) == Result::direction);
    assert(l.t.acknowledge(denial, "77", 4) && l.t.display() == Display::rejected);
    l.inhibited();

    Layout other;
    other.accept(deliver(other.t.drive(0, 4)), 4);
    auto retry = deliver(other.t.drive(-100, 5));
    assert(result(deliver(other.d.receive(retry, a, 5))) == Result::direction);
    assert(result(deliver(other.d.receive(retry, a, 6, Motion::stationary))) == Result::ticket);
    other.inhibited();

    Layout ok;
    ok.accept(deliver(ok.t.drive(0, 4)), 4);
    ok.accept(deliver(ok.t.drive(-100, 5)), 5, Motion::stationary);
    assert(ok.d.demand() == -100);
    ok.d.trip();
    assert(ok.d.tripped() && !ok.d.authorize(a, 6));
    ok.d.clear_trip();
    ok.inhibited();
    assert(result(deliver(ok.d.receive(ok.drive, a, 7))) == Result::ticket);
}

void time_and_counter_limits() {
    Layout l;
    assert(!l.t.drive(65537, 4));
    auto ack = deliver(l.d.receive(deliver(l.t.heartbeat(5)), a, 5));
    assert(!l.t.acknowledge(ack, "77", 15));
    assert(l.t.display() == Display::stale && !l.t.drive(5, 15));
    l.d.advance(4);
    l.inhibited();
    assert(l.d.exhausted() && !l.d.authorize(a, 6));
    Decoder late{"77", 1, 10};
    assert(!late.authorize(a, UINT64_MAX - 9) && late.exhausted());
    Throttle last{"A", "77", 1, 10, UINT64_MAX};
    assert(!last.claim(l.offer, "77", 0));
    assert(last.display() == Display::stale);
    Throttle reserve{"A", "77", 1, 10, UINT64_MAX - 1};
    assert(!reserve.claim(l.offer, "77", 0));
    auto last_stop = deliver(reserve.stop(1));
    assert(std::get<Command>(last_stop.body).request_id == UINT64_MAX);
    assert(!reserve.stop(2));
    Layout quiet;
    quiet.t.advance(12);
    assert(quiet.t.display() == Display::stale);
    assert(!quiet.t.heartbeat(12));
}

void offer_and_feedback_guards() {
    Decoder d{"77", 1, 10};
    Throttle t{"A", "77", 1, 10, 0};
    assert(!d.authorize({"A", false, true}, 0));
    auto first = deliver(d.authorize(a, 0));
    auto expired = deliver(t.claim(first, "77", 0));
    assert(result(deliver(d.receive(expired, a, 10))) == Result::ticket);
    assert(d.inhibited());
    t.reset();
    auto second = deliver(d.authorize(a, 11));
    auto claim = deliver(t.claim(second, "77", 11));
    auto ack = deliver(d.receive(claim, a, 12));
    assert(t.acknowledge(ack, "77", 12));
    auto drive = deliver(t.drive(100, 13));
    assert(result(deliver(d.receive(drive, a, 13))) == Result::direction);
    assert(d.inhibited());

    auto third = deliver(d.authorize(a, 14));
    t.reset();
    auto pending = deliver(t.claim(third, "77", 14));
    d.inhibit();
    assert(result(deliver(d.receive(pending, a, 15))) == Result::ticket);
    assert(d.inhibited());
}

int main() {
    offer_and_feedback_guards();
    reboot();
    lost_ack();
    reorder();
    competition();
    stop_preempts();
    recovery();
    expiry();
    throttle_reset();
    lost_stop();
    direction_and_trip();
    time_and_counter_limits();
}
