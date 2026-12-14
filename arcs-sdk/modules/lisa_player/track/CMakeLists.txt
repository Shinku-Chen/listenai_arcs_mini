cmake_minimum_required(VERSION 3.5.0)
project(platform_track)

if(COMMAND listenai_library_named)
    listenai_library_named(platform_track)

    file(GLOB_RECURSE PLATFORM_TRACK_SRC "./arcs_track.c")

    get_filename_component(LISA_PLAYER_SDK_MODULES_DIR
        "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
    get_filename_component(LISA_PLAYER_SDK_ROOT
        "${LISA_PLAYER_SDK_MODULES_DIR}/.." ABSOLUTE)

    listenai_include_directories(
        ..
        ../utils
        ../schedule/track
        ${LISA_PLAYER_SDK_ROOT}/system/os/inc
        ${LISA_PLAYER_SDK_ROOT}/system/log
    )

    listenai_library_sources(
        ${PLATFORM_TRACK_SRC}
    )
    if(CONFIG_SDK_MODULE_LISA_PLAYER_PCM_GAP_DIAG)
        target_compile_definitions(platform_track PRIVATE LISA_PLAYER_PCM_GAP_DIAG)
    endif()
    return()
endif()

message(FATAL_ERROR "platform_track in arcs-sdk/modules must be built by the ARCS SDK CMake system.")
