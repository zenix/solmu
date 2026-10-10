idf_component_register(
    SRCS
        "battery_monitor.c"
    INCLUDE_DIRS "include"
    REQUIRES
        freertos
        esp_common
        log
        esp_driver_i2c
        esp_driver_gpio
)
