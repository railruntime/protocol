// SPDX-License-Identifier: GPL-3.0-only
#include "link.hpp"
#include <cassert>

using railruntime::simulation::Link;
using Loss = Link::Loss;
using namespace railruntime::wireless;

static void start(Link& l) {
    l.local("offer", 0);
    l.send("claim", 10);
    l.send("drive 300", 20);
    assert(l.decoder.motor() == 300 && l.cab.acknowledged() == 300);
}

static void stopped(const Link& l) {
    assert(l.decoder.inhibited() && l.decoder.motor() == 0);
}

int main() {
    constexpr Tick deadline = 10 + window; // Drive consumes the ticket issued at claim.
    for (auto mode : {Loss::all, Loss::commands}) {
        Link l;
        start(l);
        l.loss = mode;
        l.send("stop", 30);
        assert(l.cab.display() == Display::uncertain);
        l.notify(l.decoder.sample(500), 500);
        assert(bool(l.cab.telemetry(500)) == (mode == Loss::commands));
        l.advance(deadline - 1);
        assert(l.decoder.motor() == 300);
        assert(l.cabStats.dropped == 1 && l.engineStats.watchdog == 0);
        l.advance(deadline);
        assert(l.engineStats.watchdog == 1);
        stopped(l);
        l.loss = Loss::none;
        l.send("keep", deadline + 1);
        l.send("drive 500", deadline + 2);
        stopped(l);
        l.local("offer", deadline + 3);
        l.send("claim", deadline + 4);
        assert(!l.decoder.inhibited() && l.decoder.motor() == 0);
        l.send("drive 100", deadline + 5);
        assert(l.decoder.motor() == 100);
    }
    {
        Link l;
        start(l);
        l.loss = Loss::replies;
        l.send("drive 600", 30);
        l.notify(l.decoder.sample(500), 500);
        assert(l.cab.telemetry(500) && l.cab.telemetry(500)->demand == 600);
        assert(l.cab.display() == Display::uncertain);
        l.send("stop", 510);
        stopped(l);
        assert(l.cab.display() == Display::uncertain);
    }
    {
        Link l;
        start(l);
        l.notify(l.decoder.sample(500), 500);
        l.loss = Loss::telemetry;
        l.notify(l.decoder.sample(1000), 1000);
        assert(l.cab.telemetry(500 + sample_timeout - 1));
        assert(!l.cab.telemetry(500 + sample_timeout));
        l.send("drive 400", 3000);
        assert(l.cab.acknowledged() == 400 && !l.cab.telemetry(3000));
        l.loss = Loss::none;
        l.notify(l.decoder.sample(3500), 3500);
        assert(l.cab.telemetry(3500) && l.cab.telemetry(3500)->demand == 400);
    }
    for (auto action : {"stop", "trip"}) {
        Link l;
        start(l);
        const auto delayed = l.bench.packet(l.cab.input("drive 800", 30), true);
        l.loss = Loss::all;
        l.local(action, 40);
        stopped(l);
        l.local("clear", 50);
        l.loss = Loss::none;
        l.deliver(delayed, 60);
        assert(l.engineStats.watchdog == 0 && l.engineStats.rejected == 1);
        stopped(l);
    }
    {
        Link l;
        start(l);
        const auto delayed = l.bench.packet(l.cab.input("drive 800", 30), true);
        auto damaged = delayed;
        damaged.back() ^= 1;
        l.deliver(damaged, deadline - 1);
        assert(l.decoder.motor() == 300);
        l.deliver(delayed, deadline);
        stopped(l);
        l.deliver(delayed, deadline + 1);
        stopped(l);
    }
}
