idf_component_register(
    SRCS
        "mqtt_pub.c"

        "aws_iot.c"
        "azure_iot.c"
        "tcp_send.c"
        "http_send.c"
        "influxdb_send.c"
        "gcp_wif.c"
        "modules_register.c"
    INCLUDE_DIRS "." "include"
    REQUIRES
        freertos
        esp_common
        mqtt
        esp_http_client
        esp-tls
        lwip
        mbedtls
        log
        json
        gateway_core
        gateway_security
)

target_link_libraries(${COMPONENT_LIB} INTERFACE
    "-Wl,--whole-archive" $<TARGET_FILE:${COMPONENT_LIB}> "-Wl,--no-whole-archive"
)
