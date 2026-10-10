idf_component_register(
    SRCS "unit_test_main.c"
    INCLUDE_DIRS "."
    PRIV_REQUIRES unity esp_netif esp_event
)
