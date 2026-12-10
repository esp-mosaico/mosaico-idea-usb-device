idf_component_register(
    SRCS "usbd_board.c"
    INCLUDE_DIRS "include"
    REQUIRES esp_common usbd_types
    PRIV_REQUIRES esp-mosaico-bsp esp_mosaico_app_recovery esp_hw_support nvs_flash esp_timer log
)
