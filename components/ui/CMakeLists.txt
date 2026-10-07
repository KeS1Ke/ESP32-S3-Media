idf_component_register(SRCS "src/ui_state.c" "src/ui_widgets.c" "src/ui_menu.c" "src/ui_home.c"
                            "src/ui_gallery.c" "src/ui_audio.c" "src/ui_settings.c" "src/ui_shell.c"
                       INCLUDE_DIRS "include"
                       PRIV_INCLUDE_DIRS "src"
                       REQUIRES lvgl board media esp_lcd esp_timer esp_psram freertos
                       EMBED_FILES "${CMAKE_SOURCE_DIR}/assets/menu-bg-320x240.rgb565"
                                    "${CMAKE_SOURCE_DIR}/assets/menu-bg-240x320.rgb565"
                                    "${CMAKE_SOURCE_DIR}/assets/school-320x240.rgb565"
                                    "${CMAKE_SOURCE_DIR}/assets/school-240x320.rgb565"
                                    "${CMAKE_SOURCE_DIR}/assets/icons/icon-home.rgb565a8"
                                    "${CMAKE_SOURCE_DIR}/assets/icons/icon-gallery.rgb565a8"
                                    "${CMAKE_SOURCE_DIR}/assets/icons/icon-audio.rgb565a8"
                                    "${CMAKE_SOURCE_DIR}/assets/icons/icon-settings.rgb565a8"
                                    "${CMAKE_SOURCE_DIR}/assets/vinyl/disc-132.rgb565a8"
                                    "${CMAKE_SOURCE_DIR}/assets/vinyl/disc-132-cyan.rgb565a8"
                                    "${CMAKE_SOURCE_DIR}/assets/vinyl/transport-prev.rgb565a8"
                                    "${CMAKE_SOURCE_DIR}/assets/vinyl/transport-play.rgb565a8"
                                    "${CMAKE_SOURCE_DIR}/assets/vinyl/transport-pause.rgb565a8"
                                    "${CMAKE_SOURCE_DIR}/assets/vinyl/transport-next.rgb565a8")

# LVGL draws every page through a per-pixel software renderer, and the project's
# -Og leaves it several times slower than it needs to be: a full-screen Gallery
# repaint costs ~100 ms of CPU, which is what makes switching pages feel
# sluggish. Only LVGL is built at -O2; the project's own code stays at -Og. The
# option is appended to the component's own, so it comes after the -Og carried in
# the global cflags. The name is the component manager's directory name for the
# dependency declared as "lvgl/lvgl" in idf_component.yml.
idf_component_get_property(lvgl_lib lvgl__lvgl COMPONENT_LIB)
target_compile_options(${lvgl_lib} PRIVATE -O2)
