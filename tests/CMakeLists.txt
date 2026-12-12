# Copyright (c) 2026 Diego Asanza
# SPDX-License-Identifier: Apache-2.0
#
# Unit tests. Host only; needs network access on first configure (Unity).

include(FetchContent)
FetchContent_Declare(unity
    GIT_REPOSITORY https://github.com/ThrowTheSwitch/Unity.git
    GIT_TAG v2.6.1
    GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(unity)

option(MODBUSFREE_TEST_SANITIZERS "Build the tests with ASan and UBSan" ON)
set(MBF_SAN "")
if(MODBUSFREE_TEST_SANITIZERS AND CMAKE_C_COMPILER_ID MATCHES "GNU|Clang" AND NOT WIN32)
    set(MBF_SAN -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=all)
endif()

# Each configuration under test gets its own generated modbusfree_config.h.
function(mbf_test_config name)
    set(dir ${CMAKE_CURRENT_BINARY_DIR}/config/${name})
    modbusfree_write_config(${dir}/modbusfree_config.h ${ARGN})
    set(MBF_CONFIG_DIR ${dir} PARENT_SCOPE)
endfunction()

# The stack under test, with every feature enabled. Built separately from the
# `modbusfree` target so the tests do not depend on the user's options.
mbf_test_config(full MB_TCP_ENABLED=1 MB_FUNC_READ_FILE_ENABLED=1 MB_FUNC_WRITE_FILE_ENABLED=1)
add_library(mbf_test_core STATIC ${MODBUSFREE_SOURCES})
target_include_directories(mbf_test_core
    PUBLIC ${MBF_CONFIG_DIR} ${PROJECT_SOURCE_DIR}/include ${PROJECT_SOURCE_DIR}/src)
target_compile_features(mbf_test_core PUBLIC c_std_99)
set_target_properties(mbf_test_core PROPERTIES C_EXTENSIONS OFF)
target_compile_options(mbf_test_core PRIVATE ${MODBUSFREE_WARNINGS} ${MBF_SAN})
target_link_options(mbf_test_core PUBLIC ${MBF_SAN})

set(SUPPORT_SOURCES
    support/model.c support/frames.c support/fake_port.c
    support/harness_common.c support/harness.c)

# Three flavours of the harness: built-in event slot, port event queue, and
# buffered serial I/O (serial_send / mb_port_on_rx_bytes).
set(MBF_FLAVOURS builtin portev bufio)
foreach(flavour ${MBF_FLAVOURS})
    add_library(mbf_test_support_${flavour} STATIC ${SUPPORT_SOURCES})
    target_include_directories(mbf_test_support_${flavour} PUBLIC support)
    target_link_libraries(mbf_test_support_${flavour} PUBLIC mbf_test_core unity)
    target_compile_options(mbf_test_support_${flavour} PUBLIC ${MBF_SAN})
    target_compile_options(mbf_test_support_${flavour} PRIVATE -Wall -Wextra)
endforeach()
target_compile_definitions(mbf_test_support_portev PUBLIC H_PORT_EVENTS)
target_compile_definitions(mbf_test_support_bufio PUBLIC H_BUFFERED_IO)

file(GLOB TEST_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/test_*.c)
foreach(src ${TEST_SOURCES})
    get_filename_component(name ${src} NAME_WE)
    foreach(flavour ${MBF_FLAVOURS})
        set(exe ${name}_${flavour})
        add_executable(${exe} ${src})
        target_link_libraries(${exe} PRIVATE mbf_test_support_${flavour})
        target_compile_options(${exe} PRIVATE -Wall -Wextra)
        add_test(NAME ${exe} COMMAND ${exe})
    endforeach()
endforeach()

# A reduced build: MB_PDU_SIZE_MAX 32, one custom handler slot and 5 byte
# ASCII transmit blocks, for the behaviour that depends on them.
mbf_test_config(small MB_TCP_ENABLED=1 MB_FUNC_READ_FILE_ENABLED=1 MB_FUNC_WRITE_FILE_ENABLED=1
    MB_PDU_SIZE_MAX=32 MB_FUNC_HANDLERS_MAX=1
    MB_SER_TX_CHUNK=5)
add_library(mbf_test_core_small STATIC ${MODBUSFREE_SOURCES})
target_include_directories(mbf_test_core_small
    PUBLIC ${MBF_CONFIG_DIR} ${PROJECT_SOURCE_DIR}/include ${PROJECT_SOURCE_DIR}/src)
target_compile_features(mbf_test_core_small PUBLIC c_std_99)
set_target_properties(mbf_test_core_small PROPERTIES C_EXTENSIONS OFF)
target_compile_options(mbf_test_core_small PRIVATE ${MODBUSFREE_WARNINGS} ${MBF_SAN})
target_link_options(mbf_test_core_small PUBLIC ${MBF_SAN})
foreach(flavour builtin bufio)
    add_library(mbf_test_support_small_${flavour} STATIC ${SUPPORT_SOURCES})
    target_include_directories(mbf_test_support_small_${flavour} PUBLIC support)
    target_link_libraries(mbf_test_support_small_${flavour} PUBLIC mbf_test_core_small unity)
    target_compile_options(mbf_test_support_small_${flavour} PUBLIC ${MBF_SAN})
    target_compile_options(mbf_test_support_small_${flavour} PRIVATE -Wall -Wextra)
    set(exe test_small_pdu_${flavour})
    add_executable(${exe} small/test_small_pdu.c)
    target_link_libraries(${exe} PRIVATE mbf_test_support_small_${flavour})
    target_compile_options(${exe} PRIVATE -Wall -Wextra)
    add_test(NAME ${exe} COMMAND ${exe})
endforeach()
target_compile_definitions(mbf_test_support_small_bufio PUBLIC H_BUFFERED_IO)

# Reduced configurations must compile without warnings and link: a program
# that initialises every enabled mode against a stub port.
function(mbf_config_check name)
    mbf_test_config(${name} ${ARGN})
    add_executable(config_${name} config_check.c ${MODBUSFREE_SOURCES})
    target_include_directories(config_${name} PRIVATE
        ${MBF_CONFIG_DIR} ${PROJECT_SOURCE_DIR}/include ${PROJECT_SOURCE_DIR}/src)
    target_compile_features(config_${name} PRIVATE c_std_99)
    set_target_properties(config_${name} PROPERTIES C_EXTENSIONS OFF)
    target_compile_options(config_${name} PRIVATE ${MODBUSFREE_WARNINGS})
    add_test(NAME config_${name} COMMAND config_${name})
endfunction()

mbf_config_check(defaults)
mbf_config_check(rtu_only MB_RTU_ENABLED=1 MB_ASCII_ENABLED=0 MB_TCP_ENABLED=0)
mbf_config_check(ascii_only MB_RTU_ENABLED=0 MB_ASCII_ENABLED=1 MB_TCP_ENABLED=0)
mbf_config_check(tcp_only MB_RTU_ENABLED=0 MB_ASCII_ENABLED=0 MB_TCP_ENABLED=1)
mbf_config_check(no_functions
    MB_FUNC_OTHER_REP_SLAVEID_ENABLED=0 MB_FUNC_READ_INPUT_ENABLED=0
    MB_FUNC_READ_HOLDING_ENABLED=0 MB_FUNC_WRITE_HOLDING_ENABLED=0
    MB_FUNC_WRITE_MULTIPLE_HOLDING_ENABLED=0 MB_FUNC_READ_COILS_ENABLED=0
    MB_FUNC_WRITE_COIL_ENABLED=0 MB_FUNC_WRITE_MULTIPLE_COILS_ENABLED=0
    MB_FUNC_READ_DISCRETE_INPUTS_ENABLED=0 MB_FUNC_READWRITE_HOLDING_ENABLED=0)
mbf_config_check(discrete_without_coils MB_FUNC_READ_COILS_ENABLED=0
    MB_FUNC_WRITE_COIL_ENABLED=0 MB_FUNC_WRITE_MULTIPLE_COILS_ENABLED=0)
mbf_config_check(write_coils_without_read MB_FUNC_READ_COILS_ENABLED=0)
mbf_config_check(all_functions MB_TCP_ENABLED=1
    MB_FUNC_READ_FILE_ENABLED=1 MB_FUNC_WRITE_FILE_ENABLED=1)
mbf_config_check(tx_complete_empty MB_RTU_TX_COMPLETE_EMPTY=1)
mbf_config_check(no_asserts MB_ASSERT_ENABLED=0 MB_FUNC_HANDLERS_MAX=20)
mbf_config_check(small_tables MB_FUNC_HANDLERS_MAX=0 MB_PDU_SIZE_MAX=12 MB_SER_TX_CHUNK=1
    MB_TCP_ENABLED=1 MB_FUNC_READ_FILE_ENABLED=1 MB_FUNC_WRITE_FILE_ENABLED=1)
mbf_config_check(no_stats MB_STATS_ENABLED=0 MB_TCP_ENABLED=1)

# The library must also build without CMake, from a copy of the example
# configuration: compile it with nothing but the example on the include path.
set(MBF_EXAMPLE_DIR ${CMAKE_CURRENT_BINARY_DIR}/config/example)
configure_file(${PROJECT_SOURCE_DIR}/include/modbusfree_config.example.h
    ${MBF_EXAMPLE_DIR}/modbusfree_config.h COPYONLY)
add_executable(config_example config_check.c ${MODBUSFREE_SOURCES})
target_include_directories(config_example PRIVATE
    ${MBF_EXAMPLE_DIR} ${PROJECT_SOURCE_DIR}/include ${PROJECT_SOURCE_DIR}/src)
target_compile_features(config_example PRIVATE c_std_99)
set_target_properties(config_example PROPERTIES C_EXTENSIONS OFF)
target_compile_options(config_example PRIVATE ${MODBUSFREE_WARNINGS})
add_test(NAME config_example COMMAND config_example)

