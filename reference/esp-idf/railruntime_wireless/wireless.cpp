// SPDX-License-Identifier: GPL-3.0-only
#include "firmware.hpp"
#include "wireless.hpp"
#include "bench_report.hpp"
#include <type_traits>
#include "link.hpp"

namespace railruntime::wireless {
namespace {
using Radio = pairing::transport::Link<Frame>;
using pairing::transport::Mac;

void send(const Record& r, Mac& mac, Diagnostics& stats, const Outbound& packet) {
    if (!packet) return;
    ++stats.tx;
    Frame out{};
    if (seal(r, mac, *packet, out)) Radio::send(r, out);
    else std::puts("RR AUTH ERROR");
}

template<class Device>
void serve(Device& device, const Record& r, Mac& mac) {
    Diagnostics stats;
    char line[24]{};
    std::size_t used = 0;
    Tick next = 0;
    [[maybe_unused]] Tick next_sample = 0;
    [[maybe_unused]] Reporter reporter;
    for (;;) {
        const auto now = static_cast<Tick>(esp_timer_get_time() / 1000);
        if constexpr (std::is_same_v<Device, SimulatedDecoder>) stats.advance(device, now);
        else device.advance(now);
        bool busy = false;
        char text[32];
        const auto count = read(STDIN_FILENO, text, sizeof text);
        for (int i = 0; i < count; ++i) {
            const auto c = text[i];
            if (c == '\r' || c == '\n') {
                if (used && used <= sizeof line) {
                    if (std::string_view(line, used) == "RR VERSION") {
                        firmware(r.local.role, "wireless");
                        used = 0;
                        continue;
                    }
                    busy = true;
                    send(r, mac, stats, device.input({line, used}, now));
                    report(device);
                }
                used = 0;
            } else if (used < sizeof line) {
                line[used++] = c;
            } else {
                used = sizeof line + 1;
            }
        }
        Radio::Packet packet{};
        if (xQueueReceive(Radio::inbox, &packet, 0) == pdTRUE) {
            busy = true;
            ++stats.rx;
            auto result = device.receive(r, mac, packet.source, packet.frame, now);
            if constexpr (std::is_same_v<Device, SimulatedDecoder>) {
                stats.reply(result);
                send(r, mac, stats, result);
            }
            if (result) report(device);
        }
        if constexpr (std::is_same_v<Device, SimulatedDecoder>) {
            if (!busy && now >= next_sample) {
                send(r, mac, stats, device.sample(now));
                next_sample = now + sample_interval;
            }
        } else {
            reporter.update(device, now);
        }
        if (now >= next) {
            report(device);
            stats.report(std::is_same_v<Device, SimulatedDecoder> ? "decoder" : "cab");
            next = now + 2000;
        }
        vTaskDelay(1);
    }
}
}  // namespace

void run(pairing::Role role) {
    firmware(role, "wireless");
    const char* endpoint = role == pairing::Role::decoder ? "decoder" : "cab";
    std::printf("RR BOOT %s %d\n", endpoint, static_cast<int>(esp_reset_reason()));
    pairing::transport::Store store;
    Record record{};
    Mac mac;
    std::uint32_t epoch{};
    if (!pairing::transport::start(role, store, record)) return;
    if (record.paired() && !store.reserve(record, epoch)) {
        std::puts("RR STORAGE_ERROR");
        return;
    }
    if (!record.paired() || !Radio::connect(record, mac)) {
        std::puts("RR OFFLINE: check pairing, storage and radio");
        return;
    }
    if (role == pairing::Role::decoder) {
        std::puts("RR SIM ONLY: offer / stop / trip / clear");
        SimulatedDecoder decoder(record, epoch);
        serve(decoder, record, mac);
    } else {
        std::puts("RR CAB: claim / drive -1000..1000 / keep / stop");
        Cab cab(record, epoch);
        serve(cab, record, mac);
    }
}
}  // namespace railruntime::wireless
