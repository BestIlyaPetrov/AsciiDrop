idf_component_register(
    SRCS
        "app_main.c"
        "ble_transport.c"
        "button.c"
        "display.c"
        "keyboard.c"
    INCLUDE_DIRS "."
    PRIV_REQUIRES bt nvs_flash esp_driver_gpio esp_driver_spi esp_lcd
)
