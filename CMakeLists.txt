# Copyright (c) 2026 Diego Asanza
# SPDX-License-Identifier: Apache-2.0

cmake_minimum_required(VERSION 3.16)

project(modbusfree
    VERSION 2.0.0
    DESCRIPTION "Modbus RTU/ASCII/TCP server stack for embedded systems"
    LANGUAGES C)

if(CMAKE_SOURCE_DIR STREQUAL PROJECT_SOURCE_DIR)
    set(MODBUSFREE_IS_TOP_LEVEL ON)
else()
    set(MODBUSFREE_IS_TOP_LEVEL OFF)
endif()

include(GNUInstallDirs)
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/ModbusfreeConfigHeader.cmake)

# The header carries the version too: both must agree.
file(STRINGS ${CMAKE_CURRENT_SOURCE_DIR}/include/modbusfree.h _mbf_version_lines
    REGEX "^#define MB_VERSION_(MAJOR|MINOR|PATCH) [0-9]+$")
string(REGEX REPLACE ".*MAJOR ([0-9]+);.*MINOR ([0-9]+);.*PATCH ([0-9]+).*" "\\1.\\2.\\3"
    _mbf_header_version "${_mbf_version_lines}")
if(NOT _mbf_header_version STREQUAL PROJECT_VERSION)
    message(FATAL_ERROR "modbusfree: modbusfree.h says version ${_mbf_header_version}, "
        "CMakeLists.txt says ${PROJECT_VERSION}")
endif()

# ------------------------------------------------------------ configuration --
# Every option ends up in the generated modbusfree_config.h. See
# include/modbusfree_config.example.h for what each one does.

option(MODBUSFREE_RTU "Modbus RTU support" ON)
option(MODBUSFREE_ASCII "Modbus ASCII support" ON)
option(MODBUSFREE_TCP "Modbus TCP support" OFF)
set(MODBUSFREE_ASCII_TIMEOUT_SEC 1 CACHE STRING "Modbus ASCII character timeout in seconds (1..3)")
option(MODBUSFREE_RTU_TX_COMPLETE_EMPTY
    "RTU: the port's transmitter interrupt means 'transmission complete'" OFF)

set(MODBUSFREE_ASCII_TX_CHUNK 32 CACHE STRING "Largest block passed to serial_send() in ASCII mode (1..513)")
set(MODBUSFREE_PDU_SIZE_MAX 253 CACHE STRING "Largest PDU accepted and sent (12..253)")
set(MODBUSFREE_HANDLERS_MAX 4 CACHE STRING "Custom function handlers per instance (0..127)")

option(MODBUSFREE_FUNC_FC01 "FC01 Read Coils" ON)
option(MODBUSFREE_FUNC_FC02 "FC02 Read Discrete Inputs" ON)
option(MODBUSFREE_FUNC_FC03 "FC03 Read Holding Registers" ON)
option(MODBUSFREE_FUNC_FC04 "FC04 Read Input Registers" ON)
option(MODBUSFREE_FUNC_FC05 "FC05 Write Single Coil" ON)
option(MODBUSFREE_FUNC_FC06 "FC06 Write Single Register" ON)
option(MODBUSFREE_FUNC_FC15 "FC15 Write Multiple Coils" ON)
option(MODBUSFREE_FUNC_FC16 "FC16 Write Multiple Registers" ON)
option(MODBUSFREE_FUNC_FC17 "FC17 Report Slave ID" ON)
option(MODBUSFREE_FUNC_FC20 "FC20 Read File Record" OFF)
option(MODBUSFREE_FUNC_FC21 "FC21 Write File Record" OFF)
option(MODBUSFREE_FUNC_FC23 "FC23 Read/Write Multiple Registers" ON)

option(MODBUSFREE_ASSERT "Internal consistency checks with assert()" ON)
option(MODBUSFREE_STATS "Per-instance counters for mb_get_stats()" ON)

# ------------------------------------------------------------ build options --

if(MODBUSFREE_IS_TOP_LEVEL AND NOT CMAKE_CROSSCOMPILING)
    set(MODBUSFREE_TESTS_DEFAULT ON)
else()
    set(MODBUSFREE_TESTS_DEFAULT OFF)
endif()
option(MODBUSFREE_BUILD_TESTS "Build the unit tests (host only)" ${MODBUSFREE_TESTS_DEFAULT})
option(MODBUSFREE_INSTALL "Generate the install target" ${MODBUSFREE_IS_TOP_LEVEL})
option(MODBUSFREE_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" OFF)

# --------------------------------------------------------------- validation --

if(NOT (MODBUSFREE_RTU OR MODBUSFREE_ASCII OR MODBUSFREE_TCP))
    message(FATAL_ERROR "modbusfree: enable at least one of MODBUSFREE_RTU, MODBUSFREE_ASCII, MODBUSFREE_TCP")
endif()

function(_modbusfree_check_range name min max)
    if(NOT ${name} MATCHES "^[0-9]+$" OR ${name} LESS ${min} OR ${name} GREATER ${max})
        message(FATAL_ERROR "modbusfree: ${name} must be ${min}..${max}, got '${${name}}'")
    endif()
endfunction()
_modbusfree_check_range(MODBUSFREE_ASCII_TIMEOUT_SEC 1 3)
_modbusfree_check_range(MODBUSFREE_ASCII_TX_CHUNK 1 513)
_modbusfree_check_range(MODBUSFREE_PDU_SIZE_MAX 12 253)
_modbusfree_check_range(MODBUSFREE_HANDLERS_MAX 0 127)

# ------------------------------------------------------------ config header --

macro(_modbusfree_bool var)
    if(${var})
        set(${var}_01 1)
    else()
        set(${var}_01 0)
    endif()
endmacro()
foreach(opt RTU ASCII TCP RTU_TX_COMPLETE_EMPTY ASSERT STATS
        FUNC_FC01 FUNC_FC02 FUNC_FC03 FUNC_FC04 FUNC_FC05 FUNC_FC06
        FUNC_FC15 FUNC_FC16 FUNC_FC17 FUNC_FC20 FUNC_FC21 FUNC_FC23)
    _modbusfree_bool(MODBUSFREE_${opt})
endforeach()

set(MODBUSFREE_GENERATED_INCLUDE_DIR ${CMAKE_CURRENT_BINARY_DIR}/include)
modbusfree_write_config(${MODBUSFREE_GENERATED_INCLUDE_DIR}/modbusfree_config.h ALL
    MB_RTU_ENABLED=${MODBUSFREE_RTU_01}
    MB_ASCII_ENABLED=${MODBUSFREE_ASCII_01}
    MB_TCP_ENABLED=${MODBUSFREE_TCP_01}
    MB_ASCII_TIMEOUT_SEC=${MODBUSFREE_ASCII_TIMEOUT_SEC}
    MB_RTU_TX_COMPLETE_EMPTY=${MODBUSFREE_RTU_TX_COMPLETE_EMPTY_01}
    MB_SER_TX_CHUNK=${MODBUSFREE_ASCII_TX_CHUNK}
    MB_PDU_SIZE_MAX=${MODBUSFREE_PDU_SIZE_MAX}
    MB_FUNC_HANDLERS_MAX=${MODBUSFREE_HANDLERS_MAX}
    MB_FUNC_READ_COILS_ENABLED=${MODBUSFREE_FUNC_FC01_01}
    MB_FUNC_READ_DISCRETE_INPUTS_ENABLED=${MODBUSFREE_FUNC_FC02_01}
    MB_FUNC_READ_HOLDING_ENABLED=${MODBUSFREE_FUNC_FC03_01}
    MB_FUNC_READ_INPUT_ENABLED=${MODBUSFREE_FUNC_FC04_01}
    MB_FUNC_WRITE_COIL_ENABLED=${MODBUSFREE_FUNC_FC05_01}
    MB_FUNC_WRITE_HOLDING_ENABLED=${MODBUSFREE_FUNC_FC06_01}
    MB_FUNC_WRITE_MULTIPLE_COILS_ENABLED=${MODBUSFREE_FUNC_FC15_01}
    MB_FUNC_WRITE_MULTIPLE_HOLDING_ENABLED=${MODBUSFREE_FUNC_FC16_01}
    MB_FUNC_OTHER_REP_SLAVEID_ENABLED=${MODBUSFREE_FUNC_FC17_01}
    MB_FUNC_READ_FILE_ENABLED=${MODBUSFREE_FUNC_FC20_01}
    MB_FUNC_WRITE_FILE_ENABLED=${MODBUSFREE_FUNC_FC21_01}
    MB_FUNC_READWRITE_HOLDING_ENABLED=${MODBUSFREE_FUNC_FC23_01}
    MB_ASSERT_ENABLED=${MODBUSFREE_ASSERT_01}
    MB_STATS_ENABLED=${MODBUSFREE_STATS_01})

# ------------------------------------------------------------------ library --

set(MODBUSFREE_SOURCES
    ${CMAKE_CURRENT_SOURCE_DIR}/src/mb.c
    ${CMAKE_CURRENT_SOURCE_DIR}/src/mb_rtu.c
    ${CMAKE_CURRENT_SOURCE_DIR}/src/mb_ascii.c
    ${CMAKE_CURRENT_SOURCE_DIR}/src/mb_ser.c
    ${CMAKE_CURRENT_SOURCE_DIR}/src/mb_tcp.c
    ${CMAKE_CURRENT_SOURCE_DIR}/src/mb_crc.c
    ${CMAKE_CURRENT_SOURCE_DIR}/src/mb_func_coils.c
    ${CMAKE_CURRENT_SOURCE_DIR}/src/mb_func_discrete.c
    ${CMAKE_CURRENT_SOURCE_DIR}/src/mb_func_holding.c
    ${CMAKE_CURRENT_SOURCE_DIR}/src/mb_func_input.c
    ${CMAKE_CURRENT_SOURCE_DIR}/src/mb_func_other.c
    ${CMAKE_CURRENT_SOURCE_DIR}/src/mb_func_file.c
    ${CMAKE_CURRENT_SOURCE_DIR}/src/mb_utils.c)

# Warnings used for the library and its tests.
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    set(MODBUSFREE_WARNINGS -Wall -Wextra -Wpedantic -Wshadow -Wconversion
        -Wsign-conversion -Wstrict-prototypes -Wmissing-prototypes -Wcast-qual)
    if(MODBUSFREE_WARNINGS_AS_ERRORS)
        list(APPEND MODBUSFREE_WARNINGS -Werror)
    endif()
elseif(MSVC)
    set(MODBUSFREE_WARNINGS /W4)
    if(MODBUSFREE_WARNINGS_AS_ERRORS)
        list(APPEND MODBUSFREE_WARNINGS /WX)
    endif()
endif()

add_library(modbusfree STATIC ${MODBUSFREE_SOURCES})
add_library(modbusfree::modbusfree ALIAS modbusfree)

# The generated config comes first, so a stray modbusfree_config.h copied
# into include/ for a non-CMake build cannot shadow it.
target_include_directories(modbusfree
    PUBLIC
        $<BUILD_INTERFACE:${MODBUSFREE_GENERATED_INCLUDE_DIR}>
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src)

target_compile_features(modbusfree PUBLIC c_std_99)
set_target_properties(modbusfree PROPERTIES
    C_EXTENSIONS OFF
    VERSION ${PROJECT_VERSION})
target_compile_options(modbusfree PRIVATE ${MODBUSFREE_WARNINGS})

# -------------------------------------------------------------------- tests --

if(MODBUSFREE_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()

# ------------------------------------------------------------------ install --

if(MODBUSFREE_INSTALL)
    include(CMakePackageConfigHelpers)

    install(TARGETS modbusfree EXPORT modbusfreeTargets
        ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR})
    install(FILES
        include/modbusfree.h
        ${MODBUSFREE_GENERATED_INCLUDE_DIR}/modbusfree_config.h
        DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
    install(EXPORT modbusfreeTargets
        NAMESPACE modbusfree::
        DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/modbusfree)

    configure_package_config_file(cmake/modbusfreeConfig.cmake.in
        ${CMAKE_CURRENT_BINARY_DIR}/modbusfreeConfig.cmake
        INSTALL_DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/modbusfree)
    write_basic_package_version_file(
        ${CMAKE_CURRENT_BINARY_DIR}/modbusfreeConfigVersion.cmake
        COMPATIBILITY SameMajorVersion)
    install(FILES
        ${CMAKE_CURRENT_BINARY_DIR}/modbusfreeConfig.cmake
        ${CMAKE_CURRENT_BINARY_DIR}/modbusfreeConfigVersion.cmake
        DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/modbusfree)
endif()
