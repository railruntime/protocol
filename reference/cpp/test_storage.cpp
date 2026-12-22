// SPDX-License-Identifier: GPL-3.0-only
#include "storage.hpp"
#include "../bench/fixture.hpp"
#include <cassert>
#include <optional>
#include <string>

using namespace railruntime::pairing;
using namespace railruntime::pairing::storage;

enum class Fault { none, read, write, commit, after_commit, verify, mismatch };

// Only durable bytes survive reconstruction. Commit errors may have either outcome.
struct Flash {
    std::optional<Image> durable;
    Image pending{};
    Fault fault{};
    Read read(Image& out) {
        if (fault == Fault::read || (fault == Fault::verify && durable)) return Read::error;
        if (!durable) return Read::missing;
        out = *durable;
        if (fault == Fault::mismatch) out.back() ^= 1;
        return Read::ok;
    }
    bool write(const Image& value) {
        pending = value;
        return fault != Fault::write;
    }
    bool commit() {
        if (fault == Fault::commit) return false;
        durable = pending;
        return fault != Fault::after_commit;
    }
};
using Disk = Store<Flash>;

bool load(Disk& disk, Record& r, const Identity& local) {
    return disk.load(r, local.role, local.mac, [&] { return local.id; });
}

void reject(const Image& bytes, const Identity& local) {
    Disk disk;
    disk.backend.durable = bytes;
    Record r;
    assert(!load(disk, r, local));
    assert(!r.paired() && !disk.save(r) && disk.backend.durable == bytes);
}

enum class Action { create, bind_peer, revoke, reserve };

void interruption(const Record& paired, Fault fault, Action action) {
    Disk disk;
    Record blank = paired;
    blank.forget();
    Record r;
    std::uint32_t epoch = 99;
    if (action != Action::create) {
        disk.backend.durable = encode(action == Action::bind_peer ? blank : paired, 7);
        assert(load(disk, r, paired.local));
    }
    disk.backend.fault = fault;
    switch (action) {
        case Action::create:
            assert(!load(disk, r, paired.local));
            break;
        case Action::bind_peer:
            assert(!bind(disk, r, paired.peer, paired.keys));
            assert(!r.paired());
            break;
        case Action::revoke: {
            const std::string id(r.local.id.data(), 12);
            assert(provision(disk, r, "RR DROP " + id) == Change::storage_error);
            assert(!r.paired());
            break;
        }
        case Action::reserve:
            assert(!disk.reserve(r, epoch) && epoch == 0);
            break;
    }
    assert(!disk.save(r));
    Disk reboot;
    reboot.backend.durable = disk.backend.durable;
    const bool persisted = fault != Fault::write && fault != Fault::commit;
    if (action == Action::create) assert(reboot.backend.durable.has_value() == persisted);
    assert(load(reboot, r, paired.local));
    const bool bound = action == Action::reserve ||
        (action == Action::bind_peer && persisted) || (action == Action::revoke && !persisted);
    assert(r.paired() == bound);
    const unsigned previous = action == Action::create ? 0u :
                              action == Action::reserve && persisted ? 8u : 7u;
    assert(reboot.backend.durable == encode(bound ? paired : blank, previous));
    if (!bound) {
        assert(!reboot.reserve(r, epoch) && !epoch);
        assert(bind(reboot, r, paired.peer, paired.keys));
    }
    assert(reboot.reserve(r, epoch) && epoch == previous + 1);
    Disk next;
    next.backend.durable = reboot.backend.durable;
    assert(load(next, r, paired.local));
    assert(next.reserve(r, epoch) && epoch == previous + 2);
}

void replay_after_power_loss() {
    using namespace railruntime::wireless;
    railruntime::simulation::Bench b;
    Disk disk;
    disk.backend.durable = encode(b.d, 0);
    Record r;
    std::uint32_t epoch{};
    assert(load(disk, r, b.engine) && disk.reserve(r, epoch));
    SimulatedDecoder before(r, epoch);
    Cab cab(b.t, 1);
    cab.receive(b.t, b.tm, b.engine.mac, b.packet(before.input("offer", 0), false), 0);
    auto claim = b.packet(cab.input("claim", 1), true);
    auto grant = before.receive(r, b.dm, b.throttle.mac, claim, 1);
    cab.receive(b.t, b.tm, b.engine.mac, b.packet(grant, false), 1);
    auto drive = b.packet(cab.input("drive 500", 2), true);
    before.receive(r, b.dm, b.throttle.mac, drive, 2);
    assert(before.motor() == 500);

    Disk reboot;
    reboot.backend.durable = disk.backend.durable;
    assert(load(reboot, r, b.engine) && reboot.reserve(r, epoch));
    SimulatedDecoder after(r, epoch);
    assert(after.input("offer", 0));
    after.receive(r, b.dm, b.throttle.mac, claim, 1);
    after.receive(r, b.dm, b.throttle.mac, drive, 2);
    assert(after.inhibited() && !after.motor());
}

int main() {
    replay_after_power_loss();
    railruntime::simulation::Bench bench;
    for (const Record& paired : {bench.d, bench.t}) {
        const auto image = encode(paired, 7);
        for (std::size_t i = 0; i < image.size(); ++i) {
            for (unsigned bit = 0; bit < 8; ++bit) {
                auto broken = image;
                broken[i] ^= static_cast<std::uint8_t>(1u << bit);
                reject(broken, paired.local);
            }
        }
        auto torn = image;
        const auto newer = encode(paired, 8);
        for (std::size_t i = sizeof(Record); i + 1 < image.size(); ++i) {
            torn[i] = newer[i];
            reject(torn, paired.local);
        }
        reject(image, paired.peer);
        auto malformed = paired;
        malformed.keys = {};
        reject(encode(malformed, 7), paired.local);
        Disk disk;
        Record r;
        disk.backend.durable = encode(paired, UINT32_MAX - 1);
        disk.backend.fault = Fault::read;
        assert(!load(disk, r, paired.local));
        disk.backend.fault = Fault::none;
        assert(load(disk, r, paired.local));
        std::uint32_t epoch{};
        assert(disk.reserve(r, epoch) && epoch == UINT32_MAX);
        assert(!disk.reserve(r, epoch) && !epoch);
        assert(disk.backend.durable == encode(paired, UINT32_MAX));
        for (auto fault : {Fault::write, Fault::commit, Fault::after_commit,
                           Fault::verify, Fault::mismatch})
            for (auto action : {Action::create, Action::bind_peer, Action::revoke, Action::reserve})
                interruption(paired, fault, action);
    }
}
