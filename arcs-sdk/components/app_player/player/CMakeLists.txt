# Copyright (c) 2025, LISTENAI
# SPDX-License-Identifier: Apache-2.0

listenai_link_libraries(m)

listenai_include_directories(./)
listenai_include_directories(${CMAKE_CURRENT_SOURCE_DIR}/../../../modules/lisa_player/include)
listenai_library_sources(lisa_player_adapter.c)
