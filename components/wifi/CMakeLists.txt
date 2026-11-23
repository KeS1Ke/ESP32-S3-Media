# Wi-Fi HAL: on-device STA setup.
idf_component_register(SRCS "src/wifi.c" "src/wifi_scan.c" "src/wifi_store.cpp"
                            "src/wifi_control.c"
                       INCLUDE_DIRS "include"
                       PRIV_INCLUDE_DIRS "src"
                       REQUIRES esp_common
                       PRIV_REQUIRES esp_wifi esp_netif esp_event esp_timer nvs_flash freertos log)

target_compile_options(${COMPONENT_LIB} PRIVATE
    "$<$<COMPILE_LANGUAGE:CXX>:-std=gnu++23;-fno-exceptions;-fno-rtti>")
