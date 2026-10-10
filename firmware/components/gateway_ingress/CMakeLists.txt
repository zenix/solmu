set(srcs
    "mqtt_sub.c"
    "mqtt_listen.c"
    "http_pull.c"
    "http_listen.c"
    "https_listen.c"
    "http_auth_helper.c"
    "ingress_auth.c"
    "tcp_listen.c"
    "gpio_adc.c"
    "mtconnect.c"
    "mtc_xml_parser.c"
    "yxml/yxml.c"
    "modules_register.c"
)

if(CONFIG_BT_ENABLED)
    list(APPEND srcs "ble_scan.c" "ble_decoders.c")
endif()

idf_component_register(
    SRCS ${srcs}
    INCLUDE_DIRS "." "include" "yxml"
    REQUIRES
        freertos
        esp_common
        mqtt
        esp_http_client
        esp_http_server
        lwip
        driver
        esp_adc
        log
        json
        gateway_core
        gateway_security
    PRIV_REQUIRES
        esp_https_server
        mbedtls
        esp-tls
        bt
)

target_link_libraries(${COMPONENT_LIB} INTERFACE
    "-Wl,--whole-archive" $<TARGET_FILE:${COMPONENT_LIB}> "-Wl,--no-whole-archive"
)
