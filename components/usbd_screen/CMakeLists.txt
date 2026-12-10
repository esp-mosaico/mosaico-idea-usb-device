idf_component_register(
    SRCS "usbd_screen.c"
    INCLUDE_DIRS "include"
    REQUIRES esp_common
    PRIV_REQUIRES usbd_jpeg esp_iris esp_timer heap log
)
