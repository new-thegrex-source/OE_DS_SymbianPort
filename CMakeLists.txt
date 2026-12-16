cmake_minimum_required(VERSION 3.25)
project(oeds LANGUAGES C)

# Optimize the tick-based game and GL scene builder by default.
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
	set(CMAKE_BUILD_TYPE RelWithDebInfo CACHE STRING "Build type" FORCE)
endif()

set(CMAKE_C_STANDARD 17)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS ON)

option(OE_SANITIZE "Build with ASan/UBSan" OFF)

find_package(PkgConfig REQUIRED)
pkg_check_modules(SDL2 REQUIRED IMPORTED_TARGET sdl2)
pkg_check_modules(ZLIB REQUIRED IMPORTED_TARGET zlib)
# QCELP-13k (all O&E sounds and music) is decoded with the system libavcodec (LGPL).
pkg_check_modules(LIBAV REQUIRED IMPORTED_TARGET libavcodec libavutil)

find_package(Python3 REQUIRED COMPONENTS Interpreter)
add_custom_target(ds_tables
    COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/build_ds_tables.py"
    VERBATIM)
add_subdirectory(src)
add_dependencies(oe ds_tables)
