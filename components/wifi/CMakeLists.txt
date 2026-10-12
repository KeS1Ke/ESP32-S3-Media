# Wi-Fi STA HAL (wifi.h v1.0, frozen). Self-contained; ui/main REQUIRE wifi.
idf_component_register(SRCS "src/wifi.c" "src/wifi_scan.c" "src/wifi_store.c"
                            "src/wifi_cfgfile.c"
                       INCLUDE_DIRS "include"
                       PRIV_INCLUDE_DIRS "src"
                       REQUIRES esp_common
                       PRIV_REQUIRES esp_wifi esp_netif esp_event esp_timer nvs_flash
                                     freertos log)
