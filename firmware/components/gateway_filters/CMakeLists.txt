idf_component_register(
    SRCS
        "range_check.c"
        "deduplicate.c"
        "rate_limit.c"
        "topic_match.c"
        "change_detect.c"
        "device_filter.c"
        "modules_register.c"
    INCLUDE_DIRS "." "include"
    REQUIRES
        freertos
        esp_common
        log
        json
        mbedtls
        gateway_core
)

target_link_libraries(${COMPONENT_LIB} INTERFACE
    "-Wl,--whole-archive" $<TARGET_FILE:${COMPONENT_LIB}> "-Wl,--no-whole-archive"
)
