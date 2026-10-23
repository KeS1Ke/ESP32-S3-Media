idf_component_register(SRCS "src/weather.c" "src/weather_parse.c"
                       INCLUDE_DIRS "include" PRIV_INCLUDE_DIRS "src"
                       REQUIRES wifi nvs_flash json esp_http_client mbedtls esp_timer freertos)
