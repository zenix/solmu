# Test subproject: builds a firmware that runs Unity unit tests.
# From repo root: cd tests/unit && idf.py build flash monitor
cmake_minimum_required(VERSION 3.16)

set(EXTRA_COMPONENT_DIRS "${CMAKE_CURRENT_LIST_DIR}/../../components")
set(TEST_COMPONENTS
    "gateway_core"
    "gateway_filters"
    "gateway_transforms"
    "gateway_ingress"
    "gateway_egress"
    "gateway_security"
    "gateway_provisioning"
    "gateway_diagnostics"
    "gateway_ota"
    "gateway_crypto"
    CACHE STRING "Components to test"
)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
idf_build_set_property(MINIMAL_BUILD ON)
project(iot_edge_gateway_test)

# Suppress -Wshadow from esp-tflite-micro third-party headers (parameter shadowing in mul.h, sub.h)
if(TARGET __idf_espressif__esp-tflite-micro)
  target_compile_options(__idf_espressif__esp-tflite-micro PRIVATE -Wno-shadow)
endif()
