if(CONFIG_BT_DUAL)
    if(CONFIG_FPU)
        message(FATAL_ERROR "bt_dual libraries do not support CONFIG_FPU")
    endif()
    set(BT_FLOAT_DIR ilp32)
    set(BT_LIB_DIR ${CMAKE_CURRENT_SOURCE_DIR}/${BT_FLOAT_DIR})

    if(CONFIG_LISA_BLUETOOTH_CLASSIC)
        listenai_link_libraries(
            ${BT_LIB_DIR}/libble.a
            ${BT_LIB_DIR}/libbt_base.a
            ${BT_LIB_DIR}/libstack.a
            ${BT_LIB_DIR}/libbt.a
            ${BT_LIB_DIR}/libbt_music.a
            ${BT_LIB_DIR}/libbt_call.a
        )
    else()
        set(BT_LIB_DIR ${CMAKE_CURRENT_SOURCE_DIR}/${BT_FLOAT_DIR})
        listenai_link_libraries(
            ${BT_LIB_DIR}/libble.a
            ${BT_LIB_DIR}/libbt_base.a
            ${BT_LIB_DIR}/libstack.a
        )
    endif()

    # BT SRAM relocation (interrupt entry points and the extra
    # CONFIG_BT_DUAL_SRAM_TEXT sections) is registered in ../CMakeLists.txt
    # so that the bt_dual and bt_single library paths cannot drift apart.
endif() # CONFIG_BT_DUAL
