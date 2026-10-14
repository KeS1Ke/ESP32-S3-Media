# Wi-Fi HAL (wifi.h v2, frozen): STA + SoftAP captive-portal provisioning.
set(WIFI_EMBED "")
set(WIFI_DEFS "")
if(EXISTS "${CMAKE_CURRENT_LIST_DIR}/web/portal.html")
    # Served as-is (text, NUL-terminated); "{{TOKEN}}" is substituted at request time.
    list(APPEND WIFI_EMBED "web/portal.html")
    list(APPEND WIFI_DEFS "WIFI_PORTAL_HAVE_PAGE=1")
else()
    message(WARNING "components/wifi/web/portal.html missing: GET / will return 503")
endif()

idf_component_register(SRCS "src/wifi.c" "src/wifi_scan.c" "src/wifi_store.c"
                            "src/wifi_prov.c" "src/wifi_portal.c" "src/wifi_dns.c"
                            "src/wifi_util.c" "src/wifi_control.c" "src/wifi_plan_portal.c"
                       INCLUDE_DIRS "include"
                       PRIV_INCLUDE_DIRS "src"
                       REQUIRES esp_common
                       PRIV_REQUIRES esp_wifi esp_netif esp_event esp_timer nvs_flash
                                     esp_http_server lwip freertos log
                       EMBED_TXTFILES ${WIFI_EMBED})
if(WIFI_DEFS)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE ${WIFI_DEFS})
endif()
