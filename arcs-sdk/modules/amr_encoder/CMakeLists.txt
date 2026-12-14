# Copyright (c) 2026, LISTENAI
# SPDX-License-Identifier: Apache-2.0

if(NOT CONFIG_SDK_MODULE_AMR_ENCODER)
    return()
endif()

if(NOT TARGET amr_nb_common)
    message(FATAL_ERROR "AMR-NB common target was not initialized")
endif()

listenai_library_named(amr_encoder)

file(GLOB AMR_NB_ENC_SOURCES src/amrnb/enc/*.c)

listenai_library_sources(
    src/amr_encoder.c
    ${AMR_NB_ENC_SOURCES})

target_include_directories(amr_encoder PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_include_directories(amr_encoder PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src/amrnb/enc
    ${CMAKE_CURRENT_SOURCE_DIR}/../amr_decoder/include
    ${CMAKE_CURRENT_SOURCE_DIR}/../amr_decoder/include/oscl
    ${CMAKE_CURRENT_SOURCE_DIR}/../amr_decoder/include/amrnb/common
    ${CMAKE_CURRENT_SOURCE_DIR}/../amr_decoder/include/common)
target_compile_definitions(amr_encoder PRIVATE
    malloc=lisa_mem_alloc
    free=lisa_mem_free)
target_compile_options(amr_encoder PRIVATE -std=c99 -Os -w)
target_link_libraries(amr_encoder PUBLIC amr_nb_common)
