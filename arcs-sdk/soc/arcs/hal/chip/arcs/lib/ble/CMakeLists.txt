if(CONFIG_BLE AND NOT CONFIG_BT_DUAL)
    if(CONFIG_FPU)
        message(FATAL_ERROR "ble libraries do not support CONFIG_FPU")
    endif()
    set(BT_FLOAT_DIR ilp32)

    if(CONFIG_LISA_BLUETOOTH_CLASSIC)
        set(BT_DUAL_LIB_ROOT ${CMAKE_CURRENT_SOURCE_DIR}/../bt_dual)
        set(BT_LIB_DIR ${BT_DUAL_LIB_ROOT}/${BT_FLOAT_DIR})

        # BT Classic only: the same six libraries rebuilt with BLE_BROADCASTER,
        # BLE_CENTRAL and BLE_OBSERVER off, so advertising, scanning and
        # connection initiation are compiled out. Fall back to the dual-mode
        # set when an SDK tree does not ship the variant, so the option stays
        # harmless for older checkouts.
        if(CONFIG_BT_CLASSIC_ONLY_LIB)
            if(EXISTS ${ARCS_LIB_ROOT}/bt_single/${BT_FLOAT_DIR})
                set(BT_LIB_DIR ${ARCS_LIB_ROOT}/bt_single/${BT_FLOAT_DIR})
                listenai_compile_definitions(BT_CLASSIC_ONLY_LIB_ACTIVE=1)
            else()
                message(WARNING
                    "CONFIG_BT_CLASSIC_ONLY_LIB=y but ${ARCS_LIB_ROOT}/bt_single/${BT_FLOAT_DIR} "
                    "is missing, linking the dual-mode Bluetooth library set instead")
            endif()
        endif()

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
endif() # CONFIG_BLE
