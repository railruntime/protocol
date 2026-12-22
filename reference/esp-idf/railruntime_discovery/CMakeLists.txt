# SPDX-License-Identifier: GPL-3.0-only
idf_component_register(SRCS "radio.cpp" INCLUDE_DIRS "." "../../cpp"
                       PRIV_REQUIRES esp_wifi esp_event esp_netif esp_timer nvs_flash log)
