idf_component_register(
    SRCS
        "crypto_store.c"
    INCLUDE_DIRS "include"
    REQUIRES
        gateway_security
        mbedtls
        esp_hw_support
        freertos
        log
        json
    PRIV_REQUIRES
        espressif__esp-cryptoauthlib
        nvs_flash
)
