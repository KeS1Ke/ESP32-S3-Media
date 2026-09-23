idf_component_register(SRCS "src/ui_state.c" "src/ui_widgets.c" "src/ui_menu.c" "src/ui_home.c"
                            "src/ui_gallery.c" "src/ui_audio.c" "src/ui_settings.c" "src/ui_shell.c"
                       INCLUDE_DIRS "include"
                       PRIV_INCLUDE_DIRS "src"
                       REQUIRES lvgl board media esp_lcd esp_timer esp_psram freertos
                       EMBED_FILES "${CMAKE_SOURCE_DIR}/assets/school-320x240.rgb565"
                                    "${CMAKE_SOURCE_DIR}/assets/school-240x320.rgb565")
