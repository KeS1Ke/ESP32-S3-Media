idf_component_register(SRCS "src/settings_store.c" "src/settings_control.c"
                       INCLUDE_DIRS "include"
                       REQUIRES esp_common
                       PRIV_REQUIRES nvs_flash freertos log)
