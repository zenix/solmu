idf_component_register(
    SRCS
        "wifi_prov.c"
    INCLUDE_DIRS "include"
    REQUIRES
        freertos
        esp_common
        esp_wifi
        nvs_flash
        esp_event
        log
        esp_netif
        gateway_crypto
        gateway_security
)
