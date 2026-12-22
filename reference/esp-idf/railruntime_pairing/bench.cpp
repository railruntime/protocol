// SPDX-License-Identifier: GPL-3.0-only
#include "bench.hpp"
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_now.h"
#include "esp_random.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "nvs_flash.h"
#include "psa/crypto.h"
#include <cstdio>
#include <unistd.h>
#include <fcntl.h>

namespace railruntime::pairing {
namespace {
struct Store {
    nvs_handle_t handle{};
    bool save(const Record& r) {
        Record check{};
        std::size_t size = sizeof check;
        return nvs_set_blob(handle, "identity", &r, sizeof r) == ESP_OK &&
               nvs_commit(handle) == ESP_OK &&
               nvs_get_blob(handle, "identity", &check, &size) == ESP_OK &&
               size == sizeof r && std::memcmp(&r, &check, size) == 0;
    }
    bool load(Record& r, Role role, const Address& mac) {
        if (nvs_open("rr_pair", NVS_READWRITE, &handle) != ESP_OK) return false;
        std::size_t size = sizeof r;
        const auto status = nvs_get_blob(handle, "identity", &r, &size);
        if (status == ESP_ERR_NVS_NOT_FOUND) {
            r.local.role = role;
            r.local.mac = mac;
            std::uint8_t random[12];
            esp_fill_random(random, sizeof random);
            for (unsigned i = 0; i < 12; ++i)
                r.local.id[i] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ234567"[random[i] & 31];
            return valid(r, role, mac) && save(r);
        }
        return status == ESP_OK && size == sizeof r && valid(r, role, mac);
    }
};

struct Mac {
    static constexpr auto algorithm = PSA_ALG_HMAC(PSA_ALG_SHA_256);
    mbedtls_svc_key_id_t key{};
    bool init(const Record& r) {
        psa_key_attributes_t attr = PSA_KEY_ATTRIBUTES_INIT;
        psa_set_key_type(&attr, PSA_KEY_TYPE_HMAC);
        psa_set_key_usage_flags(&attr, PSA_KEY_USAGE_SIGN_MESSAGE | PSA_KEY_USAGE_VERIFY_MESSAGE);
        psa_set_key_algorithm(&attr, algorithm);
        const auto status = psa_import_key(&attr, r.keys.data() + 32, 32, &key);
        psa_reset_key_attributes(&attr);
        return status == PSA_SUCCESS;
    }
    bool sign(Frame& f) {
        std::size_t size{};
        return psa_mac_compute(key, algorithm, f.data(), signed_size, f.data() + signed_size,
                               32, &size) == PSA_SUCCESS && size == 32;
    }
    bool verify(const Frame& f) {
        return psa_mac_verify(key, algorithm, f.data(), signed_size,
                              f.data() + signed_size, 32) == PSA_SUCCESS;
    }
};

struct Packet { Address source; Frame frame; };
QueueHandle_t inbox;
Address station{};
void incoming(const esp_now_recv_info_t* info, const std::uint8_t* data, int size) {
    if (!info || !info->src_addr || !info->des_addr || !data ||
        size != static_cast<int>(Frame{}.size()) ||
        std::memcmp(station.data(), info->des_addr, station.size())) return;
    Packet packet{};
    std::memcpy(packet.source.data(), info->src_addr, packet.source.size());
    std::memcpy(packet.frame.data(), data, packet.frame.size());
    xQueueSend(inbox, &packet, 0);
}

bool connect(const Record& r, Mac& mac) {
    esp_now_peer_info_t peer{};
    peer.channel = 1;
    peer.ifidx = WIFI_IF_STA;
    peer.encrypt = true;
    std::memcpy(peer.peer_addr, r.peer.mac.data(), 6);
    std::memcpy(peer.lmk, r.keys.data() + 16, 16);
    inbox = xQueueCreate(6, sizeof(Packet));
    return inbox && psa_crypto_init() == PSA_SUCCESS && mac.init(r) &&
           esp_now_init() == ESP_OK && esp_now_set_pmk(r.keys.data()) == ESP_OK &&
           esp_now_add_peer(&peer) == ESP_OK && esp_now_register_recv_cb(incoming) == ESP_OK;
}

void report(const Record& r, bool verified) {
    std::printf("RR INFO %u %.12s ", static_cast<unsigned>(r.local.role), r.local.id.data());
    for (auto b : r.local.mac) std::printf("%02x", static_cast<unsigned>(b));
    std::printf(" %.12s %u\n", r.paired() ? r.peer.id.data() : "-", verified ? 1u : 0u);
    std::fflush(stdout);
}

// Only the local wired console may change bindings. No key material is printed.
Change command(std::string_view line, Store& store, Record& r, bool verified) {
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

void send(const Record& r, const Frame& f) {
    if (esp_now_send(r.peer.mac.data(), f.data(), f.size()) != ESP_OK)
        std::puts("RR SEND_ERROR");
}
}  // namespace

void run(Role role) {
    // Radio enabled before using the ESP-IDF random source. No NVS erase fallback.
    wifi_init_config_t config = WIFI_INIT_CONFIG_DEFAULT();
    if (nvs_flash_init() != ESP_OK || esp_netif_init() != ESP_OK ||
        esp_event_loop_create_default() != ESP_OK || esp_wifi_init(&config) != ESP_OK ||
        esp_wifi_set_storage(WIFI_STORAGE_RAM) != ESP_OK ||
        esp_wifi_set_mode(WIFI_MODE_STA) != ESP_OK || esp_wifi_start() != ESP_OK ||
        esp_wifi_set_channel(1, WIFI_SECOND_CHAN_NONE) != ESP_OK ||
        esp_wifi_get_mac(WIFI_IF_STA, station.data()) != ESP_OK) {
        std::puts("RR INIT_ERROR");
        return;
    }
    if (fcntl(STDIN_FILENO, F_SETFL, O_NONBLOCK) < 0) {
        std::puts("RR CONSOLE_ERROR");
        return;
    }
    Store store;
    Record record{};
    if (!store.load(record, role, station)) {
        std::puts("RR STORAGE_ERROR");
        return;
    }
    Mac mac;
    Probe probe;
    const bool active = record.paired() && connect(record, mac);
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
                if (probe.challenge(record, mac, nonce, now, out)) send(record, out);
                next = now + (role == Role::decoder ? 2000 : 2300);
            }
            Packet packet{};
            if (xQueueReceive(inbox, &packet, 0) == pdTRUE &&
                probe.receive(record, mac, packet.source, packet.frame, now, out) == Event::respond)
                send(record, out);
            if (live != probe.live(now)) {
                live = !live;
                std::puts(live ? "RR VERIFIED" : "RR STALE");
            }
        }
        vTaskDelay(1);
    }
}
}  // namespace railruntime::pairing
