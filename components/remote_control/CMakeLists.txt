if(NOT EXISTS "${CMAKE_CURRENT_LIST_DIR}/web/remote.html")
    message(FATAL_ERROR "components/remote_control/web/remote.html missing: the control page is embedded by the component")
endif()

idf_component_register(SRCS "src/remote_control.c" "src/remote_protocol.c" "src/device_protocol.c" "src/device_mailbox.c" "src/remote_reminder.c"
                       INCLUDE_DIRS "include"
                       PRIV_INCLUDE_DIRS "src"
                       REQUIRES weather ai_control board wifi resource_guard media voice_control camera plan_monitor json esp_http_server esp_netif esp_timer esp_hw_support freertos
                       EMBED_TXTFILES "web/remote.html")
