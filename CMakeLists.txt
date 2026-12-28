cmake_minimum_required(VERSION 3.16)

# Quad flash cannot memory-map past 16 MB. Fail before the IDF build if
# an app slot or the ESP-SR model partition crosses that line.
execute_process(
    COMMAND python3 "${CMAKE_CURRENT_LIST_DIR}/tools/check_mmap_layout.py"
    RESULT_VARIABLE groky_mmap_rc
    OUTPUT_VARIABLE groky_mmap_out
    ERROR_VARIABLE groky_mmap_err
)
if(NOT groky_mmap_rc EQUAL 0)
    message(FATAL_ERROR "mmap layout check failed:\n${groky_mmap_out}${groky_mmap_err}")
endif()

if(DEFINED SDKCONFIG AND NOT SDKCONFIG STREQUAL "")
    set(groky_sdkconfig_path "${SDKCONFIG}")
elseif(DEFINED ENV{SDKCONFIG} AND NOT "$ENV{SDKCONFIG}" STREQUAL "")
    set(groky_sdkconfig_path "$ENV{SDKCONFIG}")
else()
    set(groky_sdkconfig_path "${CMAKE_CURRENT_LIST_DIR}/sdkconfig")
endif()
if(DEFINED SDKCONFIG_DEFAULTS AND NOT SDKCONFIG_DEFAULTS STREQUAL "")
    set(groky_sdkconfig_defaults "${SDKCONFIG_DEFAULTS}")
elseif(DEFINED ENV{SDKCONFIG_DEFAULTS} AND NOT "$ENV{SDKCONFIG_DEFAULTS}" STREQUAL "")
    set(groky_sdkconfig_defaults "$ENV{SDKCONFIG_DEFAULTS}")
else()
    set(groky_sdkconfig_defaults "sdkconfig.defaults")
endif()
execute_process(
    COMMAND ${CMAKE_COMMAND} -E env
            "SDKCONFIG=${groky_sdkconfig_path}"
            "SDKCONFIG_DEFAULTS=${groky_sdkconfig_defaults}"
            python3 "${CMAKE_CURRENT_LIST_DIR}/tools/check_sdkconfig.py"
    RESULT_VARIABLE groky_sdkconfig_rc
    OUTPUT_VARIABLE groky_sdkconfig_out
    ERROR_VARIABLE groky_sdkconfig_err
)
if(NOT groky_sdkconfig_rc EQUAL 0)
    message(FATAL_ERROR "sdkconfig check failed:\n${groky_sdkconfig_out}${groky_sdkconfig_err}")
endif()

set(GROKY_GIT_SHA "unknown")
execute_process(
    COMMAND git rev-parse HEAD
    WORKING_DIRECTORY "${CMAKE_CURRENT_LIST_DIR}"
    OUTPUT_VARIABLE groky_git_sha_out
    OUTPUT_STRIP_TRAILING_WHITESPACE
    ERROR_QUIET
    RESULT_VARIABLE groky_git_sha_rc
)
if(groky_git_sha_rc EQUAL 0 AND NOT groky_git_sha_out STREQUAL "")
    set(GROKY_GIT_SHA "${groky_git_sha_out}")
endif()
if(DEFINED ENV{GROKY_GIT_SHA} AND NOT "$ENV{GROKY_GIT_SHA}" STREQUAL "")
    set(GROKY_GIT_SHA "$ENV{GROKY_GIT_SHA}")
endif()

if(DEFINED ENV{GROKY_VERSION} AND NOT "$ENV{GROKY_VERSION}" STREQUAL "")
    set(PROJECT_VER "$ENV{GROKY_VERSION}")
else()
    set(groky_short_sha "unknown")
    execute_process(
        COMMAND git rev-parse --short=7 HEAD
        WORKING_DIRECTORY "${CMAKE_CURRENT_LIST_DIR}"
        OUTPUT_VARIABLE groky_short_sha_out
        OUTPUT_STRIP_TRAILING_WHITESPACE
        ERROR_QUIET
        RESULT_VARIABLE groky_short_sha_rc
    )
    if(groky_short_sha_rc EQUAL 0 AND NOT groky_short_sha_out STREQUAL "")
        set(groky_short_sha "${groky_short_sha_out}")
    endif()
    set(PROJECT_VER "v0.0.0-${groky_short_sha}")
endif()

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(groky)

add_custom_target(groky_dma_budget ALL
    COMMAND python3 "${CMAKE_CURRENT_LIST_DIR}/tools/check_dma_map.py"
            "${CMAKE_BINARY_DIR}/groky.map"
            "${CMAKE_BINARY_DIR}/groky.bin"
    DEPENDS gen_project_binary
    VERBATIM
)
