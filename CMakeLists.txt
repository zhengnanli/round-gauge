cmake_minimum_required(VERSION 3.16)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
# LVGL places some functions in IRAM twice; GCC 15 warns about it.
add_compile_options(-Wno-error=attributes)
set(PROJECT_VER "1.4.0")
project(round_gauge)
