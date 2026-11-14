idf_component_register(SRCS "src/ui_weather.c" "src/weather_font.c" "src/ui_reminder.c" "src/ui_remote.c" "src/ui_state.c" "src/ui_widgets.c" "src/ui_menu.c" "src/ui_home.c" "src/ui_modules.c"
                            "src/ui_gallery.c" "src/ui_audio.c" "src/ui_video.c" "src/ui_camera.c" "src/ui_plans.c" "src/ui_usage.c" "src/ui_wifi.c" "src/ui_shell.c"
                       INCLUDE_DIRS "include"
                       PRIV_INCLUDE_DIRS "src"
                       REQUIRES weather ai_control remote_control voice_control plan_monitor lvgl board media camera wifi settings_store esp_lcd esp_timer esp_psram freertos
                       EMBED_FILES "${CMAKE_SOURCE_DIR}/assets/menu-bg-320x240.rgb565"
                                    "${CMAKE_SOURCE_DIR}/assets/menu-bg-240x320.rgb565"
                                    "${CMAKE_SOURCE_DIR}/assets/school-320x240.rgb565"
                                    "${CMAKE_SOURCE_DIR}/assets/school-240x320.rgb565"
                                    "${CMAKE_SOURCE_DIR}/assets/icons/icon-settings.rgb565a8"
                                    "${CMAKE_SOURCE_DIR}/assets/icons/icon-gallery.rgb565a8"
                                    "${CMAKE_SOURCE_DIR}/assets/icons/icon-video.rgb565a8"
                                    "${CMAKE_SOURCE_DIR}/assets/icons/icon-audio.rgb565a8"
                                    "${CMAKE_SOURCE_DIR}/assets/icons/icon-camera.rgb565a8"
                                    "${CMAKE_SOURCE_DIR}/assets/icons/icon-plans.rgb565a8"
                                    "${CMAKE_SOURCE_DIR}/assets/icons/icon-modules.rgb565a8")

# LVGL draws every page through a per-pixel software renderer, and the project's
# -Og leaves it several times slower than it needs to be: a full-screen Gallery
# repaint costs ~100 ms of CPU, which is what makes switching pages feel
# sluggish. Only LVGL is built at -O2; the project's own code stays at -Og. The
# option is appended to the component's own, so it comes after the -Og carried in
# the global cflags. The name is the component manager's directory name for the
# dependency declared as "lvgl/lvgl" in idf_component.yml.
idf_component_get_property(lvgl_lib lvgl__lvgl COMPONENT_LIB)
target_compile_options(${lvgl_lib} PRIVATE -O2)
