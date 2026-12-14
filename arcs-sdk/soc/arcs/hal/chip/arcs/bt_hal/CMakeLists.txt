if(CONFIG_ARCS_HAL_BT_HAL)
    listenai_library_named(arcs_hal_bt_hal)
    listenai_compile_definitions(
        CFG_CRYPTO_IC_MUTEX=1
        # Generic AMP IPC belongs to other services too; BT remains local here.
        BT_CFG_LOCAL_HOST=1 BT_CFG_LOCAL_CONTROLLER=1
        BT_CFG_IPC_ENABLED=0 BT_CFG_IPC_BT_CHAN=0
    )
    listenai_library_sources(
        bt_app_api.c bt_app_handlers.c bt_ble_api.c bt_classic_api.c
        bt_gap_event_adapter.c bt_platform.c bt_storage_port.c
        bt_task_classic.c bt_task_control.c bt_task_core.c bt_test_api.c
    )
    if(CONFIG_BT_AUDIO)
        listenai_library_sources(bt_classic_call_api.c bt_classic_media_api.c)
    endif()
    if(NOT CONFIG_BT_CLASSIC_ONLY_LIB)
        listenai_library_sources(
            bt_task_ble.c bt_le_audio.c bt_le_audio_tmap.c bt_task_le_audio.c
        )
    endif()
    listenai_include_directories(
        ${CMAKE_CURRENT_SOURCE_DIR}
        ${ARCS_HAL_LIB_PATH}/modules/audio/api
    )
endif()
