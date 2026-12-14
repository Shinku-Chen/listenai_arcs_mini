cmake_minimum_required(VERSION 3.5.0)
project(lisa_player)

set(LISA_PLAYER_AVFORMAT_LIB
    "${CMAKE_CURRENT_SOURCE_DIR}/avformat/libavformat.a")

set(LISA_PLAYER_AVFORMAT_AAC_LIB
    "${CMAKE_CURRENT_SOURCE_DIR}/avformat/libavformat_aac.a")

set(LISA_PLAYER_AVFORMAT_SOURCE_DIR
    "${CMAKE_CURRENT_SOURCE_DIR}/avformat/source")

if(COMMAND listenai_library_named)
    if(NOT DEFINED CONFIG_SDK_MODULE_LISA_PLAYER)
        return()
    endif()

    option(LISA_PLAYER_DECODE_LOG_AUDIO_CACHE
        "Enable lisa_player decode audio cache logging"
        OFF)
    option(LISA_PLAYER_BUILD_AVFORMAT_FROM_SOURCE
        "Build avformat from its private source submodule"
        OFF)

    listenai_library_named(lisa_player)
    target_compile_options(lisa_player PRIVATE -w)

    get_filename_component(LISA_PLAYER_SDK_MODULES_DIR
        "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)
    get_filename_component(LISA_PLAYER_SDK_ROOT
        "${LISA_PLAYER_SDK_MODULES_DIR}/.." ABSOLUTE)

    execute_process(
        COMMAND git show -s --pretty=format:%h
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
        OUTPUT_VARIABLE GIT_REVISION
        ERROR_QUIET
    )

    message("Git Revision: ${GIT_REVISION}")
    add_definitions(-DGIT_REVISION=${GIT_REVISION})
    add_definitions(-DARCS_PLATFORM)
    add_definitions(-DLISTEN_ARCS_PLATFORM)
    add_definitions(-DPLAYER_PLATFORM_FREERTOS)
    add_definitions(-D_LISA_PLAYER_MP3_ENABLE_)
    add_definitions(-D_MP3_DEMUX_ERR_DATA_RETRY_)
    add_definitions(-DHELIXMP3)
    add_definitions(-DDECODE_DATA_TD_STACK_SIZE=8192)
    add_definitions(-DLISA_PLAYER_TD_STACK_SIZE=12288)
    add_definitions(-DDEMUX_DATA_TD_STACK_SIZE=8192)
    if(DEFINED CONFIG_SDK_MODULE_LISA_PLAYER AND
       NOT CONFIG_SDK_MODULE_LISA_PLAYER_NETWORK)
        add_definitions(-DONLY_OFFLINE=1)
    else()
        add_definitions(-DONLY_OFFLINE=0)
    endif()
    add_definitions(-D_LISA_PLAYER_HLS_ENABLE_)
    add_definitions(-D_LISA_PLAYER_TS_ENABLE_)
    add_definitions(-D_LISA_PLAYER_PCM_ENABLE_)
    add_definitions(-D_LISA_PLAYER_AMR_ENABLE_)
    add_definitions(-DLISA_PLAYER_FILE_POSIX)
    add_definitions(-DHTTP_DO_NOT_USE_CUSTOM_CONFIG)
    add_definitions(-Dhttp_message_needs_eof=ls_http_message_needs_eof)
    add_definitions(-Dhttp_should_keep_alive=ls_http_should_keep_alive)
    add_definitions(-Dhttp_parser_execute=ls_http_parser_execute)
    add_definitions(-Dhttp_method_str=ls_http_method_str)
    add_definitions(-Dhttp_parser_init=ls_http_parser_init)
    add_definitions(-Dhttp_errno_name=ls_http_errno_name)
    add_definitions(-Dhttp_errno_description=ls_http_errno_description)
    add_definitions(-Dhttp_parser_parse_url=ls_http_parser_parse_url)
    add_definitions(-Dhttp_parser_pause=ls_http_parser_pause)
    add_definitions(-Dhttp_body_is_final=ls_http_body_is_final)
    add_definitions(-Dhttp_parser_set_max_header_size=ls_http_parser_set_max_header_size)
    add_definitions(-Dhttp_parser_url_init=ls_http_parser_url_init)
    add_definitions(-Dhttp_status_str=ls_http_status_str)
    add_definitions(-Dhttp_parser_settings_init=ls_http_parser_settings_init)
    add_definitions(-Dhttp_parser_version=ls_http_parser_version)
    add_definitions(-DDEMUX_DATA_TD_PRIORITY=LISA_OS_PRIORITY_NORMAL)
    add_definitions(-DDECODE_DATA_TD_PRIORITY=LISA_OS_PRIORITY_NORMAL)
    add_definitions(-DPLAY_DATA_TD_PRIORITY=LISA_OS_PRIORITY_NORMAL)
    add_definitions("-Wall -g")
    add_definitions(-DHAVE_STDINT_H=1)

    if(CONFIG_SDK_MODULE_LISA_PLAYER_DECODE_LOG_AUDIO_CACHE OR LISA_PLAYER_DECODE_LOG_AUDIO_CACHE)
        target_compile_definitions(lisa_player PRIVATE LISA_PLAYER_DECODE_LOG_AUDIO_CACHE)
    endif()
    if(CONFIG_SDK_MODULE_LISA_PLAYER_PCM_GAP_DIAG)
        target_compile_definitions(lisa_player PRIVATE LISA_PLAYER_PCM_GAP_DIAG)
    endif()
    if(CONFIG_SDK_MODULE_LISA_PLAYER_HTTP_SPEED_PROBE OR LISA_PLAYER_HTTP_SPEED_PROBE)
        target_compile_definitions(lisa_player PRIVATE LISA_PLAYER_HTTP_SPEED_PROBE)
        if(DEFINED CONFIG_SDK_MODULE_LISA_PLAYER_HTTP_SPEED_PROBE_INTERVAL_MS)
            target_compile_definitions(lisa_player PRIVATE
                LISA_PLAYER_HTTP_SPEED_PROBE_INTERVAL_MS=${CONFIG_SDK_MODULE_LISA_PLAYER_HTTP_SPEED_PROBE_INTERVAL_MS})
        endif()
    endif()

    file(GLOB_RECURSE STREAM_SRC "./stream/*.c")
    file(GLOB_RECURSE SCHEDULE_SRC "./schedule/*.c")
    file(GLOB_RECURSE UTILS_SRC "./utils/*.c")

    if(NOT LISA_PLAYER_BUILD_AVFORMAT_FROM_SOURCE)
        list(APPEND SCHEDULE_SRC "./avformat/avformat_registry.c")
        target_compile_definitions(lisa_player PRIVATE _LISA_PLAYER_AAC_ENABLE_)
    endif()

    listenai_include_directories(
        ./
        ./avformat
        ./include
        ./schedule
        ./stream
        ./utils
        ${LISA_PLAYER_SDK_MODULES_DIR}/coreHTTP/source/include
        ${LISA_PLAYER_SDK_MODULES_DIR}/coreHTTP/source/interface
        ${LISA_PLAYER_SDK_MODULES_DIR}/coreHTTP/source/dependency/3rdparty/http_parser
        ${LISA_PLAYER_SDK_MODULES_DIR}/mempool/include
        ${LISA_PLAYER_SDK_MODULES_DIR}/speexdsp
        ${LISA_PLAYER_SDK_MODULES_DIR}/speexdsp/speex
        ${LISA_PLAYER_SDK_MODULES_DIR}/http_ssl/include
        ${LISA_PLAYER_SDK_ROOT}/system/os/inc
        ${LISA_PLAYER_SDK_ROOT}/system/log
    )

    add_subdirectory(track)

    listenai_library_sources(
        ${STREAM_SRC}
        ${SCHEDULE_SRC}
        ${UTILS_SRC}
    )

    if(LISA_PLAYER_BUILD_AVFORMAT_FROM_SOURCE)
        find_package(Git QUIET)
        if(NOT GIT_FOUND)
            message(FATAL_ERROR
                "Git is required to initialize the private avformat source submodule.")
        endif()

        execute_process(
            COMMAND "${GIT_EXECUTABLE}"
                -c submodule.avformat/source.update=checkout
                submodule update --init --checkout -- avformat/source
            WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
            RESULT_VARIABLE LISA_PLAYER_AVFORMAT_GIT_RESULT
            TIMEOUT 300
        )

        if(NOT LISA_PLAYER_AVFORMAT_GIT_RESULT EQUAL 0 OR
           NOT EXISTS "${LISA_PLAYER_AVFORMAT_SOURCE_DIR}/CMakeLists.txt")
            message(FATAL_ERROR
                "Failed to initialize avformat/source. Check private repository access.")
        endif()

        set(LISA_PLAYER_ROOT_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
        add_subdirectory(
            "${LISA_PLAYER_AVFORMAT_SOURCE_DIR}"
            "${CMAKE_CURRENT_BINARY_DIR}/avformat-source")

        if(NOT TARGET lisa_player_avformat)
            message(FATAL_ERROR
                "The avformat source submodule did not define lisa_player_avformat.")
        endif()

        target_link_libraries(lisa_player PUBLIC lisa_player_avformat)
    else()
        if(NOT EXISTS "${LISA_PLAYER_AVFORMAT_LIB}" OR
           NOT EXISTS "${LISA_PLAYER_AVFORMAT_AAC_LIB}")
            message(FATAL_ERROR
                "Missing prebuilt avformat libraries: ${LISA_PLAYER_AVFORMAT_LIB}, ${LISA_PLAYER_AVFORMAT_AAC_LIB}.")
        endif()

        add_library(lisa_player_avformat_prebuilt STATIC IMPORTED)
        set_target_properties(lisa_player_avformat_prebuilt PROPERTIES
            IMPORTED_LOCATION "${LISA_PLAYER_AVFORMAT_LIB}")

        add_library(lisa_player_avformat_aac_prebuilt STATIC IMPORTED)
        set_target_properties(lisa_player_avformat_aac_prebuilt PROPERTIES
            IMPORTED_LOCATION "${LISA_PLAYER_AVFORMAT_AAC_LIB}")

        target_link_libraries(lisa_player PUBLIC
            "-Wl,--start-group"
            lisa_player_avformat_aac_prebuilt
            lisa_player_avformat_prebuilt
            "-Wl,--end-group")
    endif()

    listenai_link_libraries(m)
    return()
endif()

message(FATAL_ERROR "lisa_player in arcs-sdk/modules must be built by the ARCS SDK CMake system.")
