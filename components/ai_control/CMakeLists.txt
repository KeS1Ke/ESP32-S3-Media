idf_component_register(SRCS "src/ai_control.c" "src/ai_protocol.c"
                       INCLUDE_DIRS "include" PRIV_INCLUDE_DIRS "src"
                       REQUIRES voice_control media wifi plan_monitor nvs_flash json esp_http_client mbedtls esp_timer esp_hw_support freertos)
