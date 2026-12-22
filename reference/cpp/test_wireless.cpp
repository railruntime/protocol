// SPDX-License-Identifier: GPL-3.0-only
#include "wireless_control.hpp"
#include "../bench/fixture.hpp"
#include <cassert>

using namespace railruntime::wireless;
using namespace railruntime::pairing;
using Packet = railruntime::wireless::Frame;

using railruntime::simulation::Bench;

struct Run : Bench {
    SimulatedDecoder decoder{d, 1};
    Cab cab{t, 1};
    Packet offer{}, grant{}, drive{}, ack{};

    Outbound deliver(const Packet& f, Tick now) {
        return decoder.receive(d, dm, throttle.mac, f, now);
    }

    bool notify(const Packet& f, Tick now) {
        return cab.receive(t, tm, engine.mac, f, now);
    }

    void command(std::string_view line, Tick now) {
        auto request = packet(cab.input(line, now), true);
        assert(notify(packet(deliver(request, now), false), now));
    }

    Run() {
        assert(!cab.input("drive 250", 0));
        offer = packet(decoder.input("offer", 0), false);
        assert(notify(offer, 1) && cab.offered());
        assert(!cab.input("drive 250", 1));
        const auto claim = packet(cab.input("claim", 2), true);
        grant = packet(deliver(claim, 3), false);
        assert(notify(grant, 4) && cab.display() == Display::accepted);
        assert(decoder.motor() == 0);
        drive = packet(cab.input("drive 250", 5), true);
        ack = packet(deliver(drive, 6), false);
        assert(notify(ack, 7) && cab.acknowledged() == 250 && decoder.motor() == 250);
    }
};

void normal_and_stop() {
    Run l;
    for (auto bad : {"drive 1001", "drive +50", "drive 1 ", "drive -", "drive 0x01", "claim"})
        assert(!l.cab.input(bad, 8));
    l.command("drive 0", 9);
    l.command("drive -600", 10);
    assert(l.decoder.motor() == -600);
    auto delayed = l.packet(l.deliver(l.packet(l.cab.input("keep", 11), true), 12), false);
    l.command("stop", 13);
    assert(l.decoder.inhibited() && !l.decoder.motor());
    assert(!l.notify(delayed, 14) && !l.notify(l.offer, 14));
    assert(!l.cab.input("keep", 15));
    assert(l.deliver(l.drive, 16) && l.decoder.inhibited());
    assert(l.notify(l.packet(l.decoder.input("offer", 17), false), 18));
    l.command("claim", 19);
    assert(!l.decoder.inhibited() && !l.decoder.motor());
}

void authentication() {
    Run l;
    auto next = l.packet(l.cab.input("drive 500", 10), true);
    for (std::size_t i = 0; i < next.size(); ++i) {
        Packet damaged = next;
        damaged[i] ^= 1;
        assert(!l.deliver(damaged, 11));
    }
    HostMac wrong{};
    assert(!l.decoder.receive(l.d, wrong, l.throttle.mac, next, 12));
    assert(!l.decoder.receive(l.d, l.dm, l.engine.mac, next, 13));
    assert(!l.deliver(l.ack, 14));
    auto unbound = l.d;
    unbound.forget();
    assert(!l.decoder.receive(unbound, l.dm, l.throttle.mac, next, 15));
    assert(l.decoder.motor() == 250);
    auto reply = l.packet(l.deliver(next, 16), false);
    reply.back() ^= 1;
    assert(!l.notify(reply, 17) && l.cab.display() == Display::uncertain);
    assert(!l.cab.input("keep", 18));
    l.decoder.advance(10006);
    assert(l.decoder.inhibited() && !l.decoder.motor());
}

void lost_stop() {
    Run l;
    const auto beat = l.packet(l.cab.input("keep", 8), true);
    assert(l.cab.input("stop", 9));  // lost
    assert(!l.notify(l.packet(l.deliver(beat, 10002), false), 10002));
    assert(l.decoder.motor() == 250);
    l.decoder.advance(10006);
    assert(!l.decoder.motor() && l.decoder.inhibited());
    l.cab.advance(10009);
    assert(l.cab.display() == Display::stale && !l.cab.input("keep", 10010));
}

void restarts() {
    Run l;
    SimulatedDecoder rebooted(l.d, 2);
    auto old = rebooted.receive(l.d, l.dm, l.throttle.mac, l.drive, 0);
    assert(old && rebooted.inhibited());
    Cab fresh(l.t, 2);
    assert(!fresh.input("drive 250", 0));
    // Even an old authenticated offer cannot make the old acknowledgement match.
    assert(fresh.receive(l.t, l.tm, l.engine.mac, l.offer, 1));
    assert(fresh.input("claim", 2));
    assert(!fresh.receive(l.t, l.tm, l.engine.mac, l.grant, 3));
    assert(!fresh.input("drive 250", 4));
    auto current = l.packet(rebooted.input("offer", 4), false);
    assert(fresh.receive(l.t, l.tm, l.engine.mac, current, 5));
    assert(!fresh.receive(l.t, l.tm, l.engine.mac, l.offer, 6));
    auto claim = l.packet(fresh.input("claim", 7), true);
    auto ack = l.packet(rebooted.receive(l.d, l.dm, l.throttle.mac, claim, 8), false);
    assert(fresh.receive(l.t, l.tm, l.engine.mac, ack, 9));
    assert(!rebooted.inhibited() && !rebooted.motor());
}

void local_safety() {
    Run l;
    l.decoder.input("trip", 8);
    assert(l.decoder.inhibited() && l.decoder.tripped() && !l.decoder.motor());
    assert(!l.decoder.input("offer", 9));
    l.decoder.input("clear", 10);
    assert(l.decoder.inhibited() && !l.decoder.tripped());
    auto offer = l.packet(l.decoder.input("offer", 11), false);
    assert(l.notify(offer, 12));
    l.decoder.input("stop", 13);
    l.command("claim", 14);
    assert(l.cab.display() == Display::rejected && l.decoder.inhibited());
}

void telemetry() {
    Run l;
    auto first = l.packet(l.decoder.sample(10), false);
    auto next = l.packet(l.decoder.sample(510), false);
    assert(l.notify(next, 511));
    auto sample = l.cab.telemetry(511);
    assert(sample && sample->sequence == 2 && sample->demand == 250 && sample->session);
    assert(sample->motion == railruntime::wire::Motion::moving);
    assert(!l.notify(first, 512) && !l.notify(next, 513));
    auto damaged = l.packet(l.decoder.sample(1000), false);
    damaged[56] ^= 1;
    assert(!l.notify(damaged, 1001));
    assert(l.cab.telemetry(2510) && !l.cab.telemetry(2511));
    assert(!l.notify(next, 2600) && !l.cab.telemetry(2600));
    assert(l.notify(l.packet(l.decoder.sample(10003), false), 10003));
    assert(l.decoder.inhibited() && l.cab.telemetry(10003)->session == 0);
    l.decoder.input("trip", 10004);
    assert(l.notify(l.packet(l.decoder.sample(10005), false), 10005));
    assert(l.cab.telemetry(10005)->tripped);
    assert(l.cab.display() == Display::stale);

    SimulatedDecoder fresh(l.d, 2);
    auto reboot = l.packet(fresh.sample(1), false);
    assert(!l.notify(reboot, 10006) && !l.cab.telemetry(10006));
    assert(!l.notify(l.offer, 10007) && !l.cab.input("keep", 10007));
    assert(l.notify(l.packet(fresh.input("offer", 2), false), 10008));
    assert(l.notify(l.packet(fresh.sample(3), false), 10009));
    assert(l.cab.telemetry(10009)->sequence == 2 && l.cab.boot() == 2);
    assert(!l.notify(next, 10010));
}

int main() {
    telemetry();
    normal_and_stop();
    authentication();
    lost_stop();
    restarts();
    local_safety();
}
