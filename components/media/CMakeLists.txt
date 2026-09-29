idf_component_register(SRCS "src/media.c" "src/audio_out.c" "src/audio_dec.c" "src/picture.c"
                            "src/video.c" "src/text_draw.c"
                            "third_party/tjpgd/tjpgd.c" "third_party/pngle/pngle.c"
                       INCLUDE_DIRS "include"
                       PRIV_INCLUDE_DIRS "src" "third_party" "third_party/tjpgd"
                                         "third_party/pngle" "third_party/font"
                       REQUIRES fatfs sdmmc esp_driver_sdspi esp_driver_i2s esp_driver_i2c
                                esp_driver_gpio esp_timer esp_psram spi_flash board
                       EMBED_FILES "third_party/font/jp16.bin")

set_source_files_properties(src/audio_dec.c third_party/tjpgd/tjpgd.c third_party/pngle/pngle.c
                            PROPERTIES COMPILE_OPTIONS "-w")
