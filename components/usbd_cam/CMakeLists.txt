idf_component_register(
    SRCS "usbd_cam.c"
    INCLUDE_DIRS "include"
    REQUIRES esp_common usbd_types usbd_ui
    PRIV_REQUIRES usbd_camera usbd_jpeg usbx mosaico_module_camera mosaico_module_mgr
                  esp-mosaico-bsp espressif__esp_video esp_mm esp_pm esp_psram esp_timer
                  heap log freertos
)
target_link_libraries(${COMPONENT_LIB} PRIVATE m)
