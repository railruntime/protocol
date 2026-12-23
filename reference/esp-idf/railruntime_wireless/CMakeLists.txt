# SPDX-License-Identifier: GPL-3.0-only
set(cpp "${CMAKE_CURRENT_LIST_DIR}/../../cpp")
idf_component_register(SRCS "wireless.cpp" "${cpp}/control.cpp" "${cpp}/wire.cpp"
                       INCLUDE_DIRS "." "${cpp}" PRIV_INCLUDE_DIRS "../railruntime_pairing"
                       PRIV_REQUIRES esp_wifi esp_event esp_netif esp_timer nvs_flash
                                     esp_hw_support mbedtls log)
include("${CMAKE_CURRENT_LIST_DIR}/../firmware.cmake")
