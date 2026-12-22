// SPDX-License-Identifier: GPL-3.0-only
#include "radio.hpp"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_now.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "nvs_flash.h"

namespace railruntime::discovery {
namespace {
constexpr char tag[] = "rr-discovery";
constexpr Address broadcast{255, 255, 255, 255, 255, 255};
constexpr std::uint8_t channel = 1;
struct Packet {
    Address source;
    bool broadcast;
    Frame frame;
};
QueueHandle_t inbox;

void incoming(const esp_now_recv_info_t* info, const std::uint8_t* data, int size) {
    if (!info || !info->src_addr || !info->des_addr || !data ||
        size != static_cast<int>(Frame{}.size())) return;
    Packet packet{};
    std::memcpy(packet.source.data(), info->src_addr, packet.source.size());
    packet.broadcast = std::memcmp(info->des_addr, broadcast.data(), broadcast.size()) == 0;
    std::memcpy(packet.frame.data(), data, packet.frame.size());
    xQueueSend(inbox, &packet, 0);
}

struct Radio {
    bool add(const Address& address) {
        esp_now_peer_info_t peer{};
        std::memcpy(peer.peer_addr, address.data(), address.size());
        peer.channel = channel;
        peer.ifidx = WIFI_IF_STA;
        return ESP_ERROR_CHECK_WITHOUT_ABORT(esp_now_add_peer(&peer)) == ESP_OK;
    }

    bool remove(const Address& address) {
        const auto result = esp_now_del_peer(address.data());
        return result == ESP_OK || result == ESP_ERR_ESPNOW_NOT_FOUND;
    }

    bool send(const Address& destination, const char* id, Role role, std::uint32_t sequence,
              bool echo) {
        Frame frame{};
        return encode(id, role, sequence, echo, frame) &&
               ESP_ERROR_CHECK_WITHOUT_ABORT(esp_now_send(destination.data(), frame.data(),
                                                           frame.size())) == ESP_OK;
    }
};

esp_err_t start() {
    // Never erase an existing NVS partition on an initialization failure.
    esp_err_t status = nvs_flash_init();
    if (status != ESP_OK) return status;
    if ((status = esp_netif_init()) != ESP_OK) return status;
    if ((status = esp_event_loop_create_default()) != ESP_OK) return status;
    wifi_init_config_t config = WIFI_INIT_CONFIG_DEFAULT();
    if ((status = esp_wifi_init(&config)) != ESP_OK) return status;
    if ((status = esp_wifi_set_storage(WIFI_STORAGE_RAM)) != ESP_OK) return status;
    if ((status = esp_wifi_set_mode(WIFI_MODE_STA)) != ESP_OK) return status;
    if ((status = esp_wifi_start()) != ESP_OK) return status;
    if ((status = esp_wifi_set_channel(channel, WIFI_SECOND_CHAN_NONE)) != ESP_OK) return status;
    if ((status = esp_now_init()) != ESP_OK) return status;
    return esp_now_register_recv_cb(incoming);
}
}  // namespace

void run(Role local, const char* id, const char* expected) {
    if (!valid_id(id) || !valid_id(expected) || std::strcmp(id, expected) == 0) {
        ESP_LOGE(tag, "Invalid bench identifiers");
        return;
    }
    inbox = xQueueCreate(8, sizeof(Packet));
    Radio radio;
    if (!inbox || ESP_ERROR_CHECK_WITHOUT_ABORT(start()) != ESP_OK || !radio.add(broadcast)) {
        ESP_LOGE(tag, "Discovery initialization failed");
        return;
    }
    ESP_LOGI(tag, "Untrusted discovery only: %s looking for %s on channel 1", id, expected);
    Listener listener(local, expected);
    std::uint32_t sent = 0;
    std::uint64_t next = 0;
    for (;;) {
        Packet packet{};
        const bool received = xQueueReceive(inbox, &packet, pdMS_TO_TICKS(50)) == pdTRUE;
        const auto now = static_cast<std::uint64_t>(esp_timer_get_time() / 1000);
        const auto expiry = listener.expire(radio, now);
        if (expiry == Event::failed) {
            ESP_LOGE(tag, "Peer removal failed. Discovery halted.");
            return;
        }
        if (expiry == Event::expired) ESP_LOGI(tag, "Peer expired: %s", expected);
        if (now >= next) {
            if (sent == UINT32_MAX) return;
            if (!radio.send(broadcast, id, local, ++sent, false))
                ESP_LOGW(tag, "Beacon enqueue failed");
            next = now + (local == Role::decoder ? 1000 : 1250);
        }
        if (!received) continue;
        const Event event = listener.receive(radio, packet.source, packet.broadcast,
                                             packet.frame, now, sent);
        if (event == Event::found) ESP_LOGI(tag, "Registered untrusted peer: %s", expected);
        if (event == Event::echo) ESP_LOGI(tag, "Echo received from %s", expected);
        if (event == Event::failed) ESP_LOGW(tag, "Peer registration failed");
        if (event == Event::found || event == Event::refreshed) {
            Advertisement beacon{};
            if (decode(packet.frame, beacon) &&
                !radio.send(packet.source, id, local, beacon.sequence, true))
                ESP_LOGW(tag, "Echo enqueue failed");
        }
    }
}
}  // namespace railruntime::discovery
