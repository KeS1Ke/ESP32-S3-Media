# One backend per Kconfig choice. Self-contained; main/ui link it later.
set(CAMERA_SRCS "")
set(CAMERA_PRIV_REQUIRES esp_psram heap)

if(CONFIG_BOX3_CAMERA_DVP)
    list(APPEND CAMERA_SRCS "src/camera_dvp.c" "src/camera_sccb.c")
    list(APPEND CAMERA_PRIV_REQUIRES esp32-camera)
else()
    # CONFIG_BOX3_CAMERA_NONE (or unset during early config)
    list(APPEND CAMERA_SRCS "src/camera_stub.c")
endif()

idf_component_register(SRCS ${CAMERA_SRCS}
                       INCLUDE_DIRS "include"
                       PRIV_INCLUDE_DIRS "src"
                       REQUIRES esp_timer freertos board
                       PRIV_REQUIRES ${CAMERA_PRIV_REQUIRES})

if(CONFIG_BOX3_CAMERA_DVP)
    foreach(sym SCCB_Probe SCCB_Read SCCB_Write SCCB_Read16 SCCB_Write16
                SCCB_Read_Addr16_Val16 SCCB_Write_Addr16_Val16)
        target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=${sym}")
    endforeach()
endif()
