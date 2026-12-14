# Copyright (c) 2026, LISTENAI
# SPDX-License-Identifier: Apache-2.0

if(NOT CONFIG_SDK_MODULE_AMR_DECODER AND
   NOT CONFIG_SDK_MODULE_AMR_ENCODER)
    return()
endif()

file(GLOB AMR_NB_COMMON_SOURCES src/amrnb/common/*.c)

# AMR-NB encoder and decoder share this implementation. Keeping it in one
# archive prevents duplicate common symbols when both modules are enabled.
add_library(amr_nb_common STATIC ${AMR_NB_COMMON_SOURCES})
target_include_directories(amr_nb_common PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${CMAKE_CURRENT_SOURCE_DIR}/include/oscl
    ${CMAKE_CURRENT_SOURCE_DIR}/include/amrnb/common
    ${CMAKE_CURRENT_SOURCE_DIR}/include/common)
target_compile_definitions(amr_nb_common PRIVATE
    malloc=lisa_mem_alloc
    free=lisa_mem_free)
target_compile_options(amr_nb_common PRIVATE -std=c99 -Os -w)
if(TARGET listenai_interface)
    target_link_libraries(amr_nb_common PUBLIC listenai_interface)
endif()

if(NOT CONFIG_SDK_MODULE_AMR_DECODER)
    return()
endif()

listenai_library_named(amr_decoder)

file(GLOB AMR_NB_DEC_SOURCES src/amrnb/dec/*.c)

listenai_library_sources(
    src/amrnb/wrapper.c
    ${AMR_NB_DEC_SOURCES})

target_include_directories(amr_decoder PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_include_directories(amr_decoder PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/include/oscl
    ${CMAKE_CURRENT_SOURCE_DIR}/include/amrnb/common
    ${CMAKE_CURRENT_SOURCE_DIR}/include/amrnb/dec
    ${CMAKE_CURRENT_SOURCE_DIR}/include/common
    ${CMAKE_CURRENT_SOURCE_DIR}/src/amrnb/dec)
target_compile_definitions(amr_decoder PRIVATE
    malloc=lisa_mem_alloc
    free=lisa_mem_free)
target_compile_options(amr_decoder PRIVATE -std=c99 -Os -w)
target_link_libraries(amr_decoder PUBLIC amr_nb_common)
