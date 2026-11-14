idf_component_register(SRCS "src/media.c" "src/media_command_queue.c" "src/audio_out.c" "src/notification_tone.c" "src/audio_input.c" "src/audio_dec.c" "src/picture.c"
                            "src/video.c" "src/text_draw.c" "src/capture.c" "src/camera_control.c"
                            "third_party/tjpgd/tjpgd.c" "third_party/pngle/pngle.c"
                            "third_party/pngle/miniz.c"
                       INCLUDE_DIRS "include"
                       PRIV_INCLUDE_DIRS "src" "third_party" "third_party/tjpgd"
                                         "third_party/pngle" "third_party/font"
                       REQUIRES fatfs sdmmc esp_driver_sdspi esp_driver_i2s esp_driver_i2c
                                esp_driver_gpio esp_timer esp_psram spi_flash board
                                espressif__esp32-camera espressif__esp_codec_dev camera
                       EMBED_FILES "third_party/font/jp16.bin")

# miniz.c is compiled here on purpose: pngle.c only takes miniz's declarations
# (its miniz.h defines MINIZ_HEADER_FILE_ONLY), so without this object the linker
# silently binds tinfl_decompress/mz_crc32 to the ESP32-S3 mask ROM. That ROM
# build is miniz 1.15 while the bundled source is 2.x -- two different decoders,
# one of which lives inside the chip and cannot be inspected or fixed.
#
# esp32s3.rom.ld defines those names with plain assignments (not PROVIDE), and an
# absolute linker-script symbol beats an object-file definition: compiling miniz.c
# alone changes nothing, it just gets dropped. Rename the colliding symbols, in
# both translation units, so pngle ends up on the bundled decoder.
set(BOX3_MINIZ_RENAME
    tinfl_decompress=box3_tinfl_decompress
    tinfl_decompress_mem_to_callback=box3_tinfl_decompress_mem_to_callback
    tinfl_decompress_mem_to_heap=box3_tinfl_decompress_mem_to_heap
    tinfl_decompress_mem_to_mem=box3_tinfl_decompress_mem_to_mem
    mz_crc32=box3_mz_crc32
    mz_adler32=box3_mz_adler32)
set_source_files_properties(third_party/pngle/miniz.c third_party/pngle/pngle.c
                            PROPERTIES COMPILE_DEFINITIONS "${BOX3_MINIZ_RENAME}")

# The project is built with -Og, which leaves the byte-at-a-time loops that
# dominate a picture decode (tinfl's inflate, pngle's unfilter, tjpgd's IDCT)
# several times slower than they need to be: a 1672x941 PNG took 19.5 s end to
# end. These files are decoders, not code anyone single-steps, so they get -O2
# while the rest of the component keeps the project default. -O2 comes last so it
# wins over the -Og from the project's cflags; the third-party files keep -w
# because they are not ours to clean up and IDF builds with -Werror.
set_source_files_properties(third_party/tjpgd/tjpgd.c third_party/pngle/pngle.c
                            third_party/pngle/miniz.c
                            PROPERTIES COMPILE_OPTIONS "-w;-O2")
set_source_files_properties(src/picture.c PROPERTIES COMPILE_OPTIONS "-O2")
# minimp3.h is a third-party header compiled inside audio_dec.c, so that one keeps
# the warning suppression the component has always given it.
set_source_files_properties(src/audio_dec.c PROPERTIES COMPILE_OPTIONS "-w;-O2")
# PCM resampling and glyph rasterization also run per sample/pixel. Keep debug
# information, but give these hot paths the same optimization as the decoders.
set_source_files_properties(src/audio_out.c src/text_draw.c PROPERTIES COMPILE_OPTIONS "-O2")
