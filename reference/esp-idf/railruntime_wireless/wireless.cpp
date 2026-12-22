// SPDX-License-Identifier: GPL-3.0-only
#include "wireless.hpp"
#include "bench_report.hpp"
#include <type_traits>
#include "link.hpp"

namespace railruntime::wireless {
namespace {
using Radio = pairing::transport::Link<Frame>;
using pairing::transport::Mac;

bool reserve(nvs_handle_t handle, std::uint32_t& epoch) {
    std::uint32_t previous = 0;
    const auto status = nvs_get_u32(handle, "epoch", &previous);
    if ((status != ESP_OK && status != ESP_ERR_NVS_NOT_FOUND) || previous == UINT32_MAX)
        return false;
    return nvs_set_u32(handle, "epoch", previous + 1) == ESP_OK &&
           nvs_commit(handle) == ESP_OK &&
           nvs_get_u32(handle, "epoch", &epoch) == ESP_OK && epoch == previous + 1;
}

void send(const Record& r, Mac& mac, const Outbound& packet) {
    if (!packet) return;
    Frame out{};
    if (seal(r, mac, *packet, out)) Radio::send(r, out);
    else std::puts("RR AUTH ERROR");
}

template<class Device>
void serve(Device& device, const Record& r, Mac& mac) {
    char line[24]{};
    std::size_t used = 0;
    Tick next = 0;
    [[maybe_unused]] Tick next_sample = 0;
    [[maybe_unused]] Reporter reporter;
    for (;;) {
        const auto now = static_cast<Tick>(esp_timer_get_time() / 1000);
        device.advance(now);
        bool busy = false;
        char text[32];
        const auto count = read(STDIN_FILENO, text, sizeof text);
        for (int i = 0; i < count; ++i) {
            const auto c = text[i];
            if (c == '\r' || c == '\n') {
                if (used && used <= sizeof line) {
                    busy = true;
                    send(r, mac, device.input({line, used}, now));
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
            auto result = device.receive(r, mac, packet.source, packet.frame, now);
            if constexpr (std::is_same_v<Device, SimulatedDecoder>) send(r, mac, result);
            if (result) report(device);
        }
        if constexpr (std::is_same_v<Device, SimulatedDecoder>) {
            if (!busy && now >= next_sample) {
                send(r, mac, device.sample(now));
                next_sample = now + sample_interval;
            }
        } else {
            reporter.update(device, now);
        }
        if (now >= next) {
            report(device);
            next = now + 2000;
        }
        vTaskDelay(1);
    }
}
}  // namespace

void run(pairing::Role role) {
    pairing::transport::Store store;
    Record record{};
    Mac mac;
    std::uint32_t epoch{};
    if (!pairing::transport::start(role, store, record) || !record.paired() ||
        !reserve(store.handle, epoch) || !Radio::connect(record, mac)) {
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
