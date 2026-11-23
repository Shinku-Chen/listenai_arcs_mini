add_subdirectory(widgets)
add_subdirectory(setting)

target_sources(
    ${LISA_UI_LIB_NAME}
    PRIVATE
    info_view.c
    lisa_ui_llm_base.c
    lisa_ui_llm_primary.c
    alarm_success_view.c
    alarm_ring_view.c
    quota_qrcode_view.c
    sd_music_sync_view.c
)

if(CONFIG_OTA)
    target_sources(${LISA_UI_LIB_NAME} PRIVATE ota_view.c)
endif()

if(CONFIG_LOG_UPLOAD)
    target_sources(${LISA_UI_LIB_NAME} PRIVATE log_upload_view.c)
endif()

target_include_directories(
    ${LISA_UI_LIB_NAME}
    PRIVATE
    ./
)

if(NOT CONFIG_BOARD_ARCS_MINI OR CONFIG_UI_GALLERY)
    target_sources(${LISA_UI_LIB_NAME} PRIVATE setting_view.c lisa_ui_keyboard_input.c)
endif()
