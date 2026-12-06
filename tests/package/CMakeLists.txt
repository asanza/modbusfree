# Copyright (c) 2026 Diego Asanza
# SPDX-License-Identifier: Apache-2.0
#
# A project that uses modbusfree, as CI builds it: against an installed
# package (find_package) or from the source tree (-DMODBUSFREE_SOURCE_DIR=).

cmake_minimum_required(VERSION 3.16)
project(modbusfree_consumer C)

if(MODBUSFREE_SOURCE_DIR)
    add_subdirectory(${MODBUSFREE_SOURCE_DIR} modbusfree)
else()
    find_package(modbusfree 2 REQUIRED)
endif()

add_executable(consumer main.c)
target_link_libraries(consumer PRIVATE modbusfree::modbusfree)
