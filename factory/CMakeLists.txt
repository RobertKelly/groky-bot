cmake_minimum_required(VERSION 3.16)

execute_process(
    COMMAND python3 "${CMAKE_CURRENT_LIST_DIR}/../tools/check_mmap_layout.py"
    RESULT_VARIABLE groky_mmap_rc
    OUTPUT_VARIABLE groky_mmap_out
    ERROR_VARIABLE groky_mmap_err
)
if(NOT groky_mmap_rc EQUAL 0)
    message(FATAL_ERROR "mmap layout check failed:\n${groky_mmap_out}${groky_mmap_err}")
endif()

set(PROJECT_VER "0.1.0")
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(groky_factory)
