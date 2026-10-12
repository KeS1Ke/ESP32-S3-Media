# Plan monitor: OpenCode Go HTTPS client + NVS key/cache store.
# UI pages / SoftAP portal / menu icons live elsewhere.
idf_component_register(SRCS "src/opencode_go.c" "src/opencode_go_parse.c" "src/usage_store.c"
                       INCLUDE_DIRS "include"
                       PRIV_INCLUDE_DIRS "src"
                       REQUIRES esp_common
                       PRIV_REQUIRES esp_http_client esp-tls esp_crt_bundle json log freertos nvs_flash)
