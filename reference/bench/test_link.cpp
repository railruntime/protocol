// SPDX-License-Identifier: GPL-3.0-only
#include "consist.hpp"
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

static unsigned outputs(Link& l, Tick now) {
    l.notify(l.decoder.sample(now), now);
    const auto* sample = l.activeCab().telemetry(now);
    assert(sample && sample->functions);
    return *sample->functions;
}

static void lighting() {
    using namespace railruntime::control;
    Link l;
    FunctionProfile profile{0, 0, 0, 900, 0, 0, 0, -1};
    Effects fx{};
    fx[0] = {forward_only, 60};
    fx[1] = {reverse_only, 40};
    fx[2] = {flash, 75, 200};
    fx[3] = {alternate, 80, 300, 8};
    assert(l.decoder.configure(profile, identity, fx));
    start(l);
    l.send("fn 0 1", 30);
    l.send("fn 1 1", 40);
    l.send("fn 2 1", 50);
    l.send("fn 3 1", 60);
    assert(outputs(l, 249) == 15);
    assert((l.decoder.levels() == Levels{60, 0, 75, 80}));
    assert(outputs(l, 250) == 15 && l.decoder.outputs() == 9);
    l.send("drive 0", 300);
    assert(l.decoder.levels()[0] == 60);
    l.send("drive -200", 310);
    assert(outputs(l, 360) == 15);
    assert((l.decoder.levels() == Levels{0, 40, 0, 0, 0, 0, 0, 80}));
    assert(outputs(l, 660) == 15 && l.decoder.levels()[3] == 80);
    assert(outputs(l, 960) == 7 && l.decoder.levels()[7] == 0);
    assert(outputs(l, 11000) == 0 && l.decoder.outputs() == 0);
    fx[3].partner = 1;
    assert(!l.decoder.configure(profile, identity, fx));
    fx[3].partner = 8;
    fx[2].interval = 0;
    assert(!l.decoder.configure(profile, identity, fx));
    fx[2] = {flash, 101};
    assert(!l.decoder.configure(profile, identity, fx));
}

static void custom_profile() {
    Link l;
    railruntime::control::FunctionProfile profile{250, 5000, 0, -1, 0, 0, 0, 0};
    auto routes = railruntime::control::identity;
    routes[0] = 8;
    routes[7] = 1;
    routes[2] = 4; // disabled slot 3 may share a channel
    assert(l.decoder.configure(profile, routes));
    start(l);
    assert(!l.decoder.configure(profile)); // never remap while moving
    l.send("fn 0 1", 30);
    l.send("fn 1 1", 50);
    l.send("fn 2 1", 70);
    assert(outputs(l, 279) == 7 && l.decoder.outputs() == 138);
    assert(outputs(l, 280) == 6 && l.decoder.outputs() == 10);
    assert(outputs(l, 5049) == 6);
    assert(outputs(l, 5050) == 4);
    l.send("drive 0", 5051);
    for (int invalid : {0, 2, 9}) {
        routes[0] = invalid;
        assert(!l.decoder.configure(profile, routes) && l.decoder.outputs() == 8);
    }
    profile[0] = 99;
    assert(!l.decoder.configure(profile) && outputs(l, 5051) == 4);
    profile[0] = 5001;
    assert(!l.decoder.configure(profile));
    profile[0] = 100;
    assert(l.decoder.configure(profile) && outputs(l, 5051) == 0);
    l.send("fn 3 1", 5052);
    assert(l.cab.display() == Display::rejected && outputs(l, 5052) == 0);
    assert(outputs(l, 15050) == 0 && l.decoder.inhibited());
}

static void function_controls() {
    Link l;
    start(l);
    for (auto bad : {"fn 8 1", "fn 0 2", "fn 1", "fn 0 1x"})
        assert(!l.cab.input(bad, 21));
    for (int i = 0; i < 8; ++i) {
        l.send("fn " + std::to_string(i) + " 1", 30);
        assert(outputs(l, 30) == (2u << i) - 1);
        assert(l.decoder.motor() == 300 && l.cab.acknowledged() == 300);
    }
    l.send("fn 1 0", 31);
    l.send("fn 1 0", 32);
    assert(outputs(l, 32) == 253);
    const auto pulse = l.bench.packet(l.cab.input("fn 2 1", 100), true);
    l.deliver(pulse, 100);
    l.deliver(pulse, 1099);
    assert(outputs(l, 1099) == 253);
    assert(outputs(l, 1100) == 249);
    l.loss = Loss::commands;
    l.send("fn 1 1", 1101);
    assert(outputs(l, 1102) == 249 && l.cab.display() == Display::uncertain);
    assert(outputs(l, window + 32) == 0);
    stopped(l);

    for (auto action : {"stop", "trip"}) {
        Link r;
        start(r);
        r.loss = Loss::replies;
        r.send("fn 7 1", 21);
        assert(outputs(r, 22) == 128 && r.cab.display() == Display::uncertain);
        r.local(action, 23);
        assert(outputs(r, 23) == 0);
    }
}

static void independentControllers() {
    railruntime::simulation::Ownership gate;
    Link l;
    assert(l.bench.throttle.id != l.gateway.throttle.id);
    assert(l.bench.throttle.mac != l.gateway.throttle.mac);
    assert(l.bench.t.keys != l.gateway.t.keys);
    gate.offer(l, "handheld", 0);
    gate.command(l, "handheld", "claim", 1);
    gate.command(l, "handheld", "drive 150", 2);
    gate.command(l, "tab1", "request", 3);
    gate.command(l, "tab2", "request", 4);
    gate.command(l, "tab2", "cancel", 5);
    gate.command(l, "handheld", "approve", 6);
    assert(gate.requester == "tab1" && l.decoder.motor() == 150);
    gate.command(l, "handheld", "drive 0", 7);
    gate.command(l, "handheld", "approve", 8);
    stopped(l);
    assert(gate.reserved == "tab1" && l.browser.offered() && !l.cab.offered());
    gate.command(l, "tab2", "claim", 9);
    stopped(l);
    gate.command(l, "tab1", "claim", 10);
    assert(gate.owner == "tab1" && l.browser.display() == Display::accepted);
    assert(l.cab.display() == Display::inhibited);
    gate.command(l, "tab2", "request", 11);
    gate.command(l, "tab1", "approve", 12);
    gate.command(l, "tab1", "claim", 13);
    stopped(l);
    gate.command(l, "tab2", "claim", 14);
    gate.command(l, "handheld", "request", 15);
    gate.command(l, "tab2", "decline", 16);
    assert(gate.requester.empty() && gate.owner == "tab2");
    gate.command(l, "handheld", "request", 17);
    gate.command(l, "handheld", "cancel", 18);
    assert(gate.requester.empty());
    gate.command(l, "handheld", "request", 19);
    gate.command(l, "tab2", "keep", 2000);
    gate.command(l, "tab2", "keep", 4000);
    l.advance(window + 19);
    gate.reconcile(l, window + 19);
    assert(gate.requester.empty() && gate.owner == "tab2");
    gate.command(l, "handheld", "request", window + 20);
    l.loss = Loss::replies;
    gate.command(l, "tab2", "approve", window + 21);
    stopped(l);
    assert(gate.offered == "none" && gate.reserved.empty() && gate.requester.empty());

    Link other;
    railruntime::simulation::Ownership control;
    control.offer(other, "handheld", 0);
    control.command(other, "handheld", "claim", 1);
    control.command(other, "handheld", "drive 200", 2);
    const auto delayed = other.bench.packet(other.cab.input("drive 450", 2), true);
    control.command(other, "tab", "stop", 3);
    stopped(other);
    assert(control.owner == "none" && other.browser.display() == Display::inhibited);
    control.offer(other, "web", 4);
    control.command(other, "tab", "claim", 5);
    other.deliver(delayed, 5);
    assert(!other.decoder.motor() && !other.decoder.inhibited());
    control.command(other, "tab", "drive 300", 6);
    control.command(other, "handheld", "request", 7);
    control.command(other, "tab", "drive 0", 8);
    control.command(other, "tab", "approve", 9);
    other.advance(window + 9);
    control.reconcile(other, window + 9);
    assert(control.reserved.empty() && control.offered == "none");
    control.command(other, "handheld", "claim", window + 10);
    stopped(other);
}

static void handoff() {
    railruntime::simulation::Ownership gate;
    Link radio;
    gate.offer(radio, "web", 0);
    gate.command(radio, "handheld", "claim", 1);
    stopped(radio);
    gate.command(radio, "tab1", "claim", 2);
    assert(gate.owner == "tab1" && !radio.decoder.motor());
    gate.command(radio, "tab2", "drive 600", 3);
    gate.command(radio, "handheld", "drive 600", 4);
    assert(!radio.decoder.motor());
    gate.command(radio, "handheld", "fn 0 1", 4);
    assert(outputs(radio, 4) == 0);
    gate.command(radio, "tab1", "fn 0 1", 5);
    assert(outputs(radio, 5) == 1);
    gate.command(radio, "tab1", "drive 300", 5);
    gate.command(radio, "tab1", "handoff", 6);
    assert(gate.owner == "tab1" && radio.decoder.motor() == 300);
    gate.command(radio, "tab1", "drive 0", 7);
    gate.command(radio, "tab1", "handoff", 8);
    stopped(radio);
    assert(outputs(radio, 8) == 0);
    assert(gate.offered == "handheld" && gate.owner == "none");
    gate.command(radio, "tab1", "claim", 9);
    stopped(radio);
    gate.command(radio, "handheld", "claim", 10);
    gate.command(radio, "handheld", "handoff", 11);
    assert(gate.offered == "web");
    gate.command(radio, "tab2", "claim", 12);
    radio.loss = Loss::replies;
    gate.command(radio, "tab2", "drive 400", 13);
    gate.command(radio, "tab2", "drive 0", 14);
    assert(radio.decoder.motor() == 400 && radio.activeCab().display() == Display::uncertain);
    gate.command(radio, "handheld", "stop", 15);
    stopped(radio);
    assert(gate.owner == "none" && gate.offered == "none");
    for (const auto loss : {Loss::commands, Loss::replies}) {
        Link l;
        railruntime::simulation::Ownership controller;
        controller.offer(l, "handheld", 0);
        controller.command(l, "handheld", "claim", 1);
        l.loss = loss;
        controller.command(l, "handheld", "handoff", 2);
        assert(controller.offered == "none");
        l.advance(window + 2);
        controller.reconcile(l, window + 2);
        stopped(l);
        assert(controller.owner == "none");
    }
}

static void handheld() {
    Link l;
    railruntime::simulation::Ownership c;
    c.offer(l, "handheld", 0);
    c.command(l, "handheld", "claim", 1);
    const auto first = c.revision;
    c.turn(l, first, 4, false, 2);
    assert(l.decoder.motor() == 100);
    c.turn(l, first, 6, false, 3);
    c.turn(l, c.revision, 41, false, 4);
    assert(l.decoder.motor() == 100);
    c.turn(l, c.revision, 8, true, 5);
    assert(l.decoder.motor() == 0);
    c.turn(l, c.revision, 3, true, 6);
    assert(l.decoder.motor() == -75);
    c.command(l, "handheld", "fn 0 1", 7);
    assert(outputs(l, 8) == 1 && l.decoder.motor() == -75);
    c.command(l, "handheld", "keep", 9);
    c.turn(l, c.revision, -40, true, 10);
    c.command(l, "handheld", "handoff", 11);
    c.command(l, "browser", "claim", 12);
    assert(c.owner == "browser");
    c.turn(l, c.revision, 40, false, 13);
    assert(l.decoder.motor() == 0);
    c.command(l, "handheld", "stop", 14);
    stopped(l);
    c.offer(l, "handheld", 15);
    c.command(l, "handheld", "claim", 16);
    l.loss = Loss::replies;
    c.turn(l, c.revision, 2, false, 17);
    c.turn(l, c.revision, 8, false, 18);
    assert(l.cab.display() == Display::uncertain && l.decoder.motor() == 50);
    l.advance(window + 16);
    stopped(l);
}

static void menu_navigation() {
    using Menu = railruntime::throttle::Menu;
    Link l;
    railruntime::simulation::Ownership c;
    railruntime::control::FunctionProfile profile{0, -1, 1000};
    Tick now = 0;
    auto press = [&](std::string_view key, int delta = 0) {
        c.navigate(l, c.revision, c.menu.revision, key, delta, profile, ++now);
    };
    press("select");
    press("select");
    press("select");
    assert(c.owner == "none" && c.menu.page == Menu::locomotive);
    c.offer(l, "handheld", ++now);
    press("select");
    assert(c.owner == "handheld" && c.menu.page == Menu::drive);
    const auto stale = c.revision;
    const auto tx = l.cabStats.tx;
    press("select");
    press("scroll", -1);
    press("select");
    assert(c.menu.page == Menu::settings);
    press("scroll", 1);
    press("select");
    assert(c.menu.step == 50 && c.menu.page == Menu::home);
    c.turn(l, c.revision, 8, false, ++now);
    press("back");
    c.turn(l, stale, 8, false, ++now);
    assert(l.cabStats.tx == tx && !l.decoder.motor());
    c.turn(l, c.revision, 3, false, ++now);
    assert(l.decoder.motor() == 150);
    press("select");
    press("scroll", 1);
    press("select");
    assert(c.menu.page == Menu::functions);
    assert(outputs(l, ++now) == 0);
    const auto old = c.menu.revision;
    press("select");
    assert(outputs(l, ++now) == 1);
    c.navigate(l, c.revision, old, "select", 0, profile, ++now);
    assert(outputs(l, ++now) == 1);
    press("scroll", 1);
    press("select");
    assert(outputs(l, ++now) == 1);
    press("scroll", -1);
    now += sample_timeout;
    const auto sent = l.cabStats.tx;
    press("select");
    assert(l.cabStats.tx == sent);
    press("back");
    press("scroll", 1);
    press("select");
    assert(c.menu.page == Menu::status);
    press("select");
    assert(c.menu.cursor == 1 && l.cabStats.tx == sent);
    c.command(l, "handheld", "stop", ++now);
    stopped(l);
    assert(c.menu.page == Menu::drive);
}

static void performance() {
    using railruntime::simulation::Performance;
    for (int sign : {-1, 1}) {
        Link l;
        assert(!l.decoder.performance({0, 10, 20, true}));
        assert(!l.decoder.performance({40, 101, 20, true}));
        assert(l.decoder.performance({40, 10, 20, true}));
        l.local("offer", 0);
        l.send("claim", 10);
        assert(!l.decoder.performance(Performance{}));
        l.send(sign > 0 ? "drive 900" : "drive -900", 20);
        assert(!l.decoder.motor());
        for (Tick t = 21; t <= 1020; ++t) l.advance(t);
        assert(l.decoder.motor() == sign * 100);
        l.advance(4020);
        assert(l.decoder.motor() == sign * 400);
        l.send(sign > 0 ? "drive 100" : "drive -100", 4020);
        l.advance(5020);
        assert(l.decoder.motor() == sign * 200);
        l.send("drive 0", 5020);
        l.notify(l.decoder.sample(5020), 5020);
        const auto* sample = l.cab.telemetry(5020);
        assert(sample && !sample->demand && sample->motion == railruntime::wire::Motion::moving);
        l.advance(6019);
        assert(l.decoder.motor() != 0);
        l.advance(6020);
        assert(l.decoder.motor() == 0 && !l.decoder.inhibited());
        l.send(sign > 0 ? "drive -100" : "drive 100", 6030);
        l.advance(6530);
        assert(l.decoder.motor() == -sign * 50);
        l.send("stop", 6531);
        stopped(l);
    }
    for (auto action : {"trip", "stop", "watchdog", "reverse"}) {
        Link l;
        assert(l.decoder.performance({50, 10, 1, true}));
        l.local("offer", 0);
        l.send("claim", 10);
        l.send("drive 500", 20);
        l.send("drive 0", 1020);
        assert(l.decoder.motor() == 100);
        if (std::string_view(action) == "watchdog") {
            l.advance(20 + window - 1);
            assert(l.decoder.motor() > 0);
            l.advance(20 + window);
            assert(l.engineStats.watchdog == 1);
        } else if (std::string_view(action) == "reverse") {
            l.send("drive -100", 1021);
        } else l.local(action, 1021);
        stopped(l);
    }
    Link l;
    railruntime::simulation::Ownership c;
    assert(l.decoder.performance({37, 10, 20, false}));
    c.offer(l, "handheld", 0);
    c.command(l, "handheld", "claim", 1);
    c.turn(l, c.revision, 40, false, 2);
    assert(l.decoder.motor() == 370 && l.cab.acknowledged() == 370);
    c.turn(l, c.revision, -40, false, 3);
    assert(l.decoder.motor() == 0);
}

static void consist_control() {
    using namespace railruntime::simulation;
    Fleet fleet;
    fleet.count = 2;
    fleet.restart(1);
    Ownership owner;
    Consist train{fleet, owner};
    train.mounts[1] = {true, true, 10};
    auto& a = *fleet.links[0];
    auto& b = *fleet.links[1];
    assert(b.decoder.performance({55, 10, 20, false}));
    assert(train.limit() == 500);
    auto enter = [&](Tick now) {
        train.handle("decoder offer", {}, now);
        train.handle("cab claim", {}, now);
        assert(train.accepted());
        outputs(a, now);
        outputs(b, now);
    };
    enter(1);
    train.drive(501, 2);
    assert(train.stopped());
    train.drive(500, 3);
    assert(a.decoder.motor() == 500 && b.decoder.motor() == -550);
    train.drive(-100, 4);
    assert(train.target == 500);
    train.handle("cab fn 0 1", {}, 5);
    assert(outputs(a, 5) == 1 && outputs(b, 5) == 0);
    train.handle("cab keep", {}, 6);
    train.handle("cab stop", {}, 7);
    stopped(a);
    stopped(b);
    assert(!fleet.local_stop_required);

    enter(8);
    train.drive(-300, 9);
    assert(a.decoder.motor() == -300 && b.decoder.motor() == 330);
    b.loss = Loss::commands;
    train.drive(-200, 10);
    stopped(a);
    assert(b.decoder.motor() == 330 && fleet.local_stop_required && owner.owner == "none");
    train.handle("decoder offer", {}, 11);
    assert(owner.offered == "none");
    b.advance(8 + window);
    stopped(b);
    assert(b.engineStats.watchdog == 1);
    b.loss = Loss::none;
    train.handle("decoder stop", {}, 11000);
    train.handle("decoder offer", {}, 11001);
    b.loss = Loss::replies;
    train.handle("cab claim", {}, 11002);
    stopped(a);
    stopped(b);
    assert(fleet.local_stop_required && owner.owner == "none");

    b.loss = Loss::none;
    train.handle("decoder stop", {}, 11003);
    enter(11004);
    train.drive(100, 11005);
    b.loss = Loss::telemetry;
    outputs(a, 13500);
    train.supervise(13500);
    stopped(a);
    stopped(b);
    assert(fleet.local_stop_required);

    b.loss = Loss::none;
    train.handle("decoder stop", {}, 14000);
    enter(14001);
    train.drive(200, 14002);
    b.local("trip", 14003);
    train.supervise(14003);
    stopped(a);
    stopped(b);
    assert(fleet.local_stop_required);
}

static void calibration() {
    using railruntime::simulation::Performance;
    Performance p{};
    for (int i = -1000; i <= 1000; ++i) assert(p.target(i) == i);
    p.curve = {18, 39, 65, 90};
    p.minimum = 6;
    p.forward = 5;
    p.reverse = -10;
    assert(p.valid() && p.target(0) == 0 && p.target(1) == 60 && p.target(-1) == -60);
    assert(p.target(250) == 189 && p.target(-500) == -351);
    assert(p.target(375) == 299 && p.target(1000) == 945 && p.target(-1000) == -810);
    p.maximum = 40;
    p.curve = {40, 65, 80, 100};
    assert(p.target(250) == 400 && p.target(-250) == -360);
    Link l;
    p.momentum = true;
    assert(l.decoder.performance(p));
    l.local("offer", 0);
    l.send("claim", 1);
    l.send("drive 10", 2);
    l.advance(602);
    assert(l.decoder.motor() == 60);
    l.send("drive 0", 602);
    l.advance(802);
    assert(l.decoder.motor() == 20);
    l.advance(902);
    assert(!l.decoder.motor());
    l.send("drive -250", 903);
    l.advance(4503);
    assert(l.decoder.motor() == -360);
    l.send("stop", 4504);
    stopped(l);
    p.curve = {40, 10, 80, 100};
    assert(!l.decoder.performance(p));
}

int main() {
    calibration();
    consist_control();
    performance();
    menu_navigation();
    handheld();
    lighting();
    custom_profile();
    function_controls();
    independentControllers();
    handoff();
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
