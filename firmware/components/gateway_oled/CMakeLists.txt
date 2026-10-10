idf_component_register(
    SRCS
        "oled_display.c"
    INCLUDE_DIRS "include"
    REQUIRES
        freertos
        esp_common
        log
        esp_driver_i2c
)
