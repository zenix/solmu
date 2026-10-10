cmake_minimum_required(VERSION 3.16)

set(EXTRA_COMPONENT_DIRS
    "${CMAKE_CURRENT_LIST_DIR}/components"
)

# Allow local overrides (Wi-Fi credentials, etc.) via sdkconfig.defaults.local.
# That file is gitignored and never committed. Values in it override sdkconfig.defaults.
if(EXISTS "${CMAKE_CURRENT_LIST_DIR}/sdkconfig.defaults.local")
    set(SDKCONFIG_DEFAULTS
        "${CMAKE_CURRENT_LIST_DIR}/sdkconfig.defaults;${CMAKE_CURRENT_LIST_DIR}/sdkconfig.defaults.local"
    )
endif()

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(iot_edge_gateway)
