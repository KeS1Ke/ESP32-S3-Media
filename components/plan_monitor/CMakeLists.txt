# OpenCode Go usage client (HTTPS + JSON). Key NVS / UI / portal live elsewhere.
idf_component_register(SRCS "src/opencode_go.c" "src/opencode_go_parse.c"
                       INCLUDE_DIRS "include"
                       PRIV_INCLUDE_DIRS "src"
                       REQUIRES esp_common
                       PRIV_REQUIRES esp_http_client esp-tls esp_crt_bundle json log freertos)
