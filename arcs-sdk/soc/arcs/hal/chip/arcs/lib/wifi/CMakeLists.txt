if(CONFIG_WIFI)
    if(DEFINED CONFIG_FPU)
        if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/ilpf32)
            set(FLOAT_DIR ilpf32)
        else()
            set(FLOAT_DIR ilp32f)
        endif()
    else()
        set(FLOAT_DIR ilp32)
    endif()

    if(CONFIG_WIFI_LWIP_DIFF_CORE)
        listenai_compile_definitions(CFG_AMP_IPC=1)
    endif()

    # Default: the full library set, SoftAP included.
    set(WIFI_LIB_DIR ${CMAKE_CURRENT_SOURCE_DIR}/${FLOAT_DIR})
    set(WIFI_SUPPLICANT_LIBS
        ${WIFI_LIB_DIR}/libwpa_supplicant_ap.a
        ${WIFI_LIB_DIR}/libwpa_supplicant_sta.a
    )

    listenai_link_libraries(
        ${WIFI_LIB_DIR}/libplf.a
        ${WIFI_LIB_DIR}/libmodule.a
        ${WIFI_LIB_DIR}/libmoduledp.a
        ${WIFI_LIB_DIR}/libumac.a
        ${WIFI_LIB_DIR}/libumacdp.a
        ${WIFI_LIB_DIR}/liblmac.a
        ${WIFI_LIB_DIR}/liblmacdp.a
        ${WIFI_SUPPLICANT_LIBS}
    )
endif() # CONFIG_WIFI

if(CONFIG_WIFI_TX_BUF_COPY)
    listenai_compile_definitions(TX_BUF_COPY=1)
endif()
