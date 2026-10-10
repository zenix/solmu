set(GATEWAY_TRANSFORMS_SRCS
    "nanopb_encode.c"
    "nanopb_decode.c"
    "json_map.c"
    "unit_convert.c"
    "aggregate.c"
    "sign_payload.c"
    "enrich_metadata.c"
    "modules_register.c"
)

set(GATEWAY_TRANSFORMS_REQUIRES
    freertos
    esp_common
    log
    json
    mbedtls
    gateway_core
    gateway_security
    spi_flash
)
if(CONFIG_GATEWAY_TRANSFORMS_TINYML)
    list(APPEND GATEWAY_TRANSFORMS_SRCS "tinyml_inference.cc")
    list(APPEND GATEWAY_TRANSFORMS_REQUIRES esp_tflite_micro)
endif()

idf_component_register(
    SRCS ${GATEWAY_TRANSFORMS_SRCS}
    INCLUDE_DIRS "." "include" "models"
    REQUIRES ${GATEWAY_TRANSFORMS_REQUIRES}
)

if(CONFIG_GATEWAY_TRANSFORMS_TINYML)
    # Ensure tinyml_inference.cc sees the macro (component may not get project config in all builds).
    target_compile_definitions(${COMPONENT_LIB} PRIVATE CONFIG_GATEWAY_TRANSFORMS_TINYML=1)
endif()

target_link_libraries(${COMPONENT_LIB} INTERFACE
    "-Wl,--whole-archive" $<TARGET_FILE:${COMPONENT_LIB}> "-Wl,--no-whole-archive"
)
