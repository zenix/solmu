cmake_minimum_required(VERSION 3.16)

set(EXTRA_COMPONENT_DIRS
    "${CMAKE_CURRENT_LIST_DIR}/components"
)

set(SDKCONFIG_DEFAULTS "${CMAKE_CURRENT_LIST_DIR}/sdkconfig.defaults")

# Build profile overlay, e.g. SOLMU_PROFILE=devkit selects
# sdkconfig.defaults.devkit (stock ESP32-C6 DevKit without ATECC608B).
if(DEFINED ENV{SOLMU_PROFILE} AND NOT "$ENV{SOLMU_PROFILE}" STREQUAL "")
    set(_profile_defaults "${CMAKE_CURRENT_LIST_DIR}/sdkconfig.defaults.$ENV{SOLMU_PROFILE}")
    if(NOT EXISTS "${_profile_defaults}")
        message(FATAL_ERROR "Unknown SOLMU_PROFILE '$ENV{SOLMU_PROFILE}': ${_profile_defaults} not found")
    endif()
    list(APPEND SDKCONFIG_DEFAULTS "${_profile_defaults}")
endif()

# Allow local overrides (Wi-Fi credentials, etc.) via sdkconfig.defaults.local.
# That file is gitignored and never committed. Values in it override the defaults above.
if(EXISTS "${CMAKE_CURRENT_LIST_DIR}/sdkconfig.defaults.local")
    list(APPEND SDKCONFIG_DEFAULTS "${CMAKE_CURRENT_LIST_DIR}/sdkconfig.defaults.local")
endif()

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(iot_edge_gateway)
