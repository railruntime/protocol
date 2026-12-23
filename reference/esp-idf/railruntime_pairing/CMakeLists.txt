# SPDX-License-Identifier: GPL-3.0-only
idf_component_register(SRCS "bench.cpp" INCLUDE_DIRS "." "../../cpp"
                       PRIV_REQUIRES esp_wifi esp_event esp_netif esp_timer nvs_flash
                                     esp_hw_support mbedtls log)
include("${CMAKE_CURRENT_LIST_DIR}/../firmware.cmake")
