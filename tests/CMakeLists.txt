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

# The stack under test, with every feature enabled, once per serial I/O
# mode. Built separately from the `modbusfree` target so the tests do not
# depend on the user's options.
function(mbf_test_core target)
    mbf_test_config(${target} MB_TCP_ENABLED=1 MB_FUNC_READ_FILE_ENABLED=1
        MB_FUNC_WRITE_FILE_ENABLED=1 ${ARGN})
    add_library(${target} STATIC ${MODBUSFREE_SOURCES})
    target_include_directories(${target}
        PUBLIC ${MBF_CONFIG_DIR} ${PROJECT_SOURCE_DIR}/include ${PROJECT_SOURCE_DIR}/src)
    target_compile_features(${target} PUBLIC c_std_99)
    set_target_properties(${target} PROPERTIES C_EXTENSIONS OFF)
    target_compile_options(${target} PRIVATE ${MODBUSFREE_WARNINGS} ${MBF_SAN})
    target_link_options(${target} PUBLIC ${MBF_SAN})
endfunction()
mbf_test_core(mbf_test_core MB_SER_BUFFERED_IO=0)
mbf_test_core(mbf_test_core_buffered MB_SER_BUFFERED_IO=1)

set(SUPPORT_SOURCES
    support/model.c support/frames.c support/fake_port.c
    support/harness_common.c support/harness.c)

# Three flavours of the harness: built-in event slot, port event queue, and
# buffered serial I/O (MB_SER_BUFFERED_IO: serial_send, mb_port_on_rx_bytes).
set(MBF_FLAVOURS builtin portev bufio)
foreach(flavour ${MBF_FLAVOURS})
    if(flavour STREQUAL "bufio")
        set(core mbf_test_core_buffered)
    else()
        set(core mbf_test_core)
    endif()
    add_library(mbf_test_support_${flavour} STATIC ${SUPPORT_SOURCES})
    target_include_directories(mbf_test_support_${flavour} PUBLIC support)
    target_link_libraries(mbf_test_support_${flavour} PUBLIC ${core} unity)
    target_compile_options(mbf_test_support_${flavour} PUBLIC ${MBF_SAN})
    target_compile_options(mbf_test_support_${flavour} PRIVATE -Wall -Wextra)
endforeach()
target_compile_definitions(mbf_test_support_portev PUBLIC H_PORT_EVENTS)

file(GLOB TEST_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/test_*.c)
foreach(src ${TEST_SOURCES})
    get_filename_component(name ${src} NAME_WE)
    foreach(flavour ${MBF_FLAVOURS})
        if(name STREQUAL "test_buffered_io" AND NOT flavour STREQUAL "bufio")
            continue() # covers what only exists with MB_SER_BUFFERED_IO
        endif()
        set(exe ${name}_${flavour})
        add_executable(${exe} ${src})
        target_link_libraries(${exe} PRIVATE mbf_test_support_${flavour})
        target_compile_options(${exe} PRIVATE -Wall -Wextra)
        add_test(NAME ${exe} COMMAND ${exe})
    endforeach()
endforeach()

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
mbf_config_check(buffered MB_SER_BUFFERED_IO=1)
mbf_config_check(buffered_rtu_only MB_SER_BUFFERED_IO=1 MB_ASCII_ENABLED=0)
mbf_config_check(buffered_ascii_only MB_SER_BUFFERED_IO=1 MB_RTU_ENABLED=0)
mbf_config_check(no_asserts MB_ASSERT_ENABLED=0 MB_FUNC_HANDLERS_MAX=20)
mbf_config_check(small_tables MB_FUNC_HANDLERS_MAX=10 MB_FUNC_OTHER_REP_SLAVEID_BUF=2)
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

