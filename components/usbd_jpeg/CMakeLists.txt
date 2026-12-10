idf_component_register(SRCS "usbd_jpeg.c"
    INCLUDE_DIRS "include"
    PRIV_REQUIRES esp_driver_jpeg log freertos)
