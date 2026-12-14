if(CONFIG_BT_DUAL AND CONFIG_LISA_BLUETOOTH_CLASSIC AND CONFIG_BT_CLASSIC_ONLY_LIB)
    if(CONFIG_FPU)
        message(FATAL_ERROR "bt_single libraries do not support CONFIG_FPU")
    endif()
    listenai_compile_definitions(BT_CLASSIC_ONLY_LIB_ACTIVE=1)
    listenai_link_libraries(
        ${CMAKE_CURRENT_SOURCE_DIR}/ilp32/libble.a
        ${CMAKE_CURRENT_SOURCE_DIR}/ilp32/libbt_base.a
        ${CMAKE_CURRENT_SOURCE_DIR}/ilp32/libstack.a
        ${CMAKE_CURRENT_SOURCE_DIR}/ilp32/libbt.a
        ${CMAKE_CURRENT_SOURCE_DIR}/ilp32/libbt_music.a
        ${CMAKE_CURRENT_SOURCE_DIR}/ilp32/libbt_call.a
    )
endif()
