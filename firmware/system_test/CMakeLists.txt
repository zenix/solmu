# System test project — boots all real modules, loads pipeline config from NVS.
# Each test scenario is loaded by pre-populating the NVS partition image before run.
#
# Build (from repo root):
#   cd system_test && idf.py set-target esp32c6 && idf.py build
cmake_minimum_required(VERSION 3.16)

set(EXTRA_COMPONENT_DIRS "${CMAKE_CURRENT_LIST_DIR}/../components")

# Allow local overrides (Wi-Fi credentials, etc.) via sdkconfig.defaults.local.
if(EXISTS "${CMAKE_CURRENT_LIST_DIR}/sdkconfig.defaults.local")
    set(SDKCONFIG_DEFAULTS
        "${CMAKE_CURRENT_LIST_DIR}/sdkconfig.defaults;${CMAKE_CURRENT_LIST_DIR}/sdkconfig.defaults.local"
    )
endif()

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(iot_edge_gateway_systest)

# Suppress -Wshadow in esp-tflite-micro (vendor code in managed_components)
if(TARGET __idf_espressif__esp-tflite-micro)
    target_compile_options(__idf_espressif__esp-tflite-micro PRIVATE -Wno-shadow)
endif()
