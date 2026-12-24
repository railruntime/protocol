// SPDX-License-Identifier: GPL-3.0-only
#include "firmware.hpp"
#include "bench.hpp"
#include "link.hpp"

namespace railruntime::pairing {
namespace {
using namespace transport;
using Radio = Link<Frame>;

void report(const Record& r, bool verified) {
    std::printf("RR INFO %u %.12s ", static_cast<unsigned>(r.local.role), r.local.id.data());
    for (auto b : r.local.mac) std::printf("%02x", static_cast<unsigned>(b));
    std::printf(" %.12s %u\n", r.paired() ? r.peer.id.data() : "-", verified ? 1u : 0u);
    std::fflush(stdout);
}

// Only the local wired console may change bindings. No key material is printed.
Change command(std::string_view line, Store& store, Record& r, bool verified) {
    if (line == "RR VERSION") {
        firmware(r.local.role, "pairing");
        return Change::rejected;
    }
    if (line == "RR INFO") {
        report(r, verified);
        return Change::rejected;
    }
    const auto result = provision(store, r, line);
    if (result != Change::rejected) {
        std::puts(result == Change::saved ? "RR SAVED" : "RR STORAGE_ERROR");
        return result;
    }
    std::puts("RR REJECTED");
    std::fflush(stdout);
    return Change::rejected;
}

Change console(Store& store, Record& r, bool verified) {
    static char line[172];
    static std::size_t used = 0;
    char input[32];
    const auto n = read(STDIN_FILENO, input, sizeof input);
    for (int i = 0; i < n; ++i) {
        const char c = input[i];
        if (c == '\n' || c == '\r') {
            const auto result = used && used <= sizeof line
                                    ? command({line, used}, store, r, verified)
                                    : Change::rejected;
            std::memset(line, 0, sizeof line);
            used = 0;
            if (result != Change::rejected) return result;
        } else if (used < sizeof line) {
            line[used++] = c;
        } else {
            used = sizeof line + 1;
        }
    }
    return Change::rejected;
}

}  // namespace

void run(Role role) {
    firmware(role, "pairing");
    Store store;
    Record record{};
    if (!start(role, store, record)) return;
    Mac mac;
    Probe probe;
    const bool active = record.paired() && Radio::connect(record, mac);
    if (record.paired() && !active) std::puts("RR LINK_ERROR");
    report(record, false);
    std::uint64_t next = 0;
    bool live = false;
    for (;;) {
        const auto now = static_cast<std::uint64_t>(esp_timer_get_time() / 1000);
        const auto change = console(store, record, probe.live(now));
        if (change != Change::rejected) {
            probe.clear();
            std::fflush(stdout);
            if (active) esp_now_deinit();
            // A failed revocation may leave the old record in flash. Never
            // automatically reboot into it after a storage error.
            if (change == Change::storage_error) return;
            vTaskDelay(pdMS_TO_TICKS(100));
            esp_restart();
        }
        if (active) {
            Frame out{};
            if (now >= next) {
                Nonce nonce{};
                esp_fill_random(nonce.data(), nonce.size());
                if (probe.challenge(record, mac, nonce, now, out)) Radio::send(record, out);
                next = now + (role == Role::decoder ? 2000 : 2300);
            }
            Radio::Packet packet{};
            if (xQueueReceive(Radio::inbox, &packet, 0) == pdTRUE &&
                probe.receive(record, mac, packet.source, packet.frame, now, out) == Event::respond)
                Radio::send(record, out);
            if (live != probe.live(now)) {
                live = !live;
                std::puts(live ? "RR VERIFIED" : "RR STALE");
            }
        }
        vTaskDelay(1);
    }
}
}  // namespace railruntime::pairing
