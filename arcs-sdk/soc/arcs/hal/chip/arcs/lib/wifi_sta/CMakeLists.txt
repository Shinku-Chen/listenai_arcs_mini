if(CONFIG_WIFI)
    if(CONFIG_FPU)
        message(FATAL_ERROR "wifi_sta libraries do not support CONFIG_FPU")
    endif()
    set(FLOAT_DIR ilp32)

    listenai_link_libraries(
        ${CMAKE_CURRENT_SOURCE_DIR}/${FLOAT_DIR}/libplf.a
        ${CMAKE_CURRENT_SOURCE_DIR}/${FLOAT_DIR}/libmodule.a
        ${CMAKE_CURRENT_SOURCE_DIR}/${FLOAT_DIR}/libmoduledp.a
        ${CMAKE_CURRENT_SOURCE_DIR}/${FLOAT_DIR}/libumac.a
        ${CMAKE_CURRENT_SOURCE_DIR}/${FLOAT_DIR}/libumacdp.a
        ${CMAKE_CURRENT_SOURCE_DIR}/${FLOAT_DIR}/liblmac.a
        ${CMAKE_CURRENT_SOURCE_DIR}/${FLOAT_DIR}/liblmacdp.a
        ${CMAKE_CURRENT_SOURCE_DIR}/${FLOAT_DIR}/libwpa_supplicant_sta.a
    )
endif()
