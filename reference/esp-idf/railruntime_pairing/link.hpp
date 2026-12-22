// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "pairing.hpp"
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
namespace transport {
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
    template<class Buffer>
    bool sign(Buffer& f) {
        std::size_t size{};
        return psa_mac_compute(key, algorithm, f.data(), (f.size() - 32), f.data() + (f.size() - 32),
                               32, &size) == PSA_SUCCESS && size == 32;
    }
    template<class Buffer>
    bool verify(const Buffer& f) {
        return psa_mac_verify(key, algorithm, f.data(), (f.size() - 32),
                              f.data() + (f.size() - 32), 32) == PSA_SUCCESS;
    }
};

template<class Frame>
struct Link {
    struct Packet { Address source; Frame frame; };
    inline static QueueHandle_t inbox{};
    inline static Address station{};
    static void incoming(const esp_now_recv_info_t* info, const std::uint8_t* data, int size) {
        if (!info || !info->src_addr || !info->des_addr || !data ||
            size != static_cast<int>(Frame{}.size()) ||
            std::memcmp(station.data(), info->des_addr, station.size())) return;
        Packet packet{};
        std::memcpy(packet.source.data(), info->src_addr, packet.source.size());
        std::memcpy(packet.frame.data(), data, packet.frame.size());
        xQueueSend(inbox, &packet, 0);
    }

    static bool connect(const Record& r, Mac& mac) {
        station = r.local.mac;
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

    static void send(const Record& r, const Frame& f) {
        if (esp_now_send(r.peer.mac.data(), f.data(), f.size()) != ESP_OK)
            std::puts("RR SEND_ERROR");
    }
};

inline bool start(Role role, Store& store, Record& record) {
    Address station{};
    // Radio enabled before using the ESP-IDF random source. No NVS erase fallback.
    wifi_init_config_t config = WIFI_INIT_CONFIG_DEFAULT();
    if (nvs_flash_init() != ESP_OK || esp_netif_init() != ESP_OK ||
        esp_event_loop_create_default() != ESP_OK || esp_wifi_init(&config) != ESP_OK ||
        esp_wifi_set_storage(WIFI_STORAGE_RAM) != ESP_OK ||
        esp_wifi_set_mode(WIFI_MODE_STA) != ESP_OK || esp_wifi_start() != ESP_OK ||
        esp_wifi_set_channel(1, WIFI_SECOND_CHAN_NONE) != ESP_OK ||
        esp_wifi_get_mac(WIFI_IF_STA, station.data()) != ESP_OK) {
        std::puts("RR INIT_ERROR");
        return false;
    }
    if (fcntl(STDIN_FILENO, F_SETFL, O_NONBLOCK) < 0) {
        std::puts("RR CONSOLE_ERROR");
        return false;
    }
    if (!store.load(record, role, station)) {
        std::puts("RR STORAGE_ERROR");
        return false;
    }
    return true;
}
}  // namespace transport
}  // namespace railruntime::pairing
