idf_component_register(
    SRCS
        "security_mgr.c"
        "tls_helper.c"
    INCLUDE_DIRS "include"
    REQUIRES
        freertos
        esp_common
        mbedtls
        log
        json
        esp-tls
)
