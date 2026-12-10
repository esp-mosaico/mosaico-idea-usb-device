idf_component_register(SRCS "app_display.c"
    INCLUDE_DIRS "include"
    REQUIRES esp-gsp
    PRIV_REQUIRES esp-mosaico-bsp esp_lcd esp_display_present esp_driver_spi log)
target_link_options(${COMPONENT_LIB} INTERFACE
    "-Wl,--wrap=spi_bus_initialize" "-Wl,--wrap=esp_lcd_new_panel_io_spi")
