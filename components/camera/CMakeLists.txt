# One backend per Kconfig choice. Self-contained; main/ui link it later.
set(CAMERA_SRCS "")
set(CAMERA_PRIV_REQUIRES esp_psram heap)

if(CONFIG_BOX3_CAMERA_UVC)
    list(APPEND CAMERA_SRCS "src/camera_uvc.c")
    list(APPEND CAMERA_PRIV_REQUIRES usb usb_host_uvc esp_new_jpeg)
elseif(CONFIG_BOX3_CAMERA_DVP)
    list(APPEND CAMERA_SRCS "src/camera_dvp.c")
else()
    # CONFIG_BOX3_CAMERA_NONE (or unset during early config)
    list(APPEND CAMERA_SRCS "src/camera_stub.c")
endif()

idf_component_register(SRCS ${CAMERA_SRCS}
                       INCLUDE_DIRS "include"
                       PRIV_INCLUDE_DIRS "src"
                       REQUIRES esp_timer freertos
                       PRIV_REQUIRES ${CAMERA_PRIV_REQUIRES})
