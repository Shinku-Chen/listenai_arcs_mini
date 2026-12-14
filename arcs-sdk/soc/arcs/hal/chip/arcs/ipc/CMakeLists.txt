cmake_minimum_required(VERSION 3.10)

set(IPC_STUB_INCLUDES
    ${ARCS_HAL_LIB_PATH}/include/rtos
    ${ARCS_HAL_LIB_PATH}/include/debug
    ${ARCS_HAL_LIB_PATH}/chip/${CHIP}/include
    ${ARCS_HAL_LIB_PATH}/chip/${CHIP}/include/ipc
    ${ARCS_HAL_LIB_PATH}/chip/${CHIP}/include/utils
    ${ARCS_HAL_LIB_PATH}/chip/${CHIP}/driver/spiflash
    ${ARCS_HAL_LIB_PATH}/chip/${CHIP}/rtos/rtos_al
)

set(IPC_COMMON_INCLUDES
    ${ARCS_HAL_LIB_PATH}/include/rtos
    ${ARCS_HAL_LIB_PATH}/include/debug
    ${ARCS_HAL_LIB_PATH}/include/driver
    ${ARCS_HAL_LIB_PATH}/include/NMSIS/Core/Include
    ${ARCS_HAL_LIB_PATH}/chip/${CHIP}/include
    ${ARCS_HAL_LIB_PATH}/chip/${CHIP}/include/wifi
    ${ARCS_HAL_LIB_PATH}/chip/${CHIP}/include/bt
    ${ARCS_HAL_LIB_PATH}/chip/${CHIP}/include/ipc
    ${ARCS_HAL_LIB_PATH}/chip/${CHIP}/include/ipc/mrpc
    ${ARCS_HAL_LIB_PATH}/chip/${CHIP}/include/utils
    ${ARCS_HAL_LIB_PATH}/chip/${CHIP}/include/net
    ${ARCS_HAL_LIB_PATH}/chip/${CHIP}/btos/task/api
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${CMAKE_CURRENT_SOURCE_DIR}/include/mrpc
    ${CMAKE_CURRENT_SOURCE_DIR}/service
    ${CMAKE_CURRENT_SOURCE_DIR}/service/wifi/mrpc
    ${CMAKE_CURRENT_SOURCE_DIR}/service/bt/mrpc
    ${CMAKE_CURRENT_SOURCE_DIR}/service/bt_c2h/mrpc
    ${CMAKE_CURRENT_SOURCE_DIR}/service/lwip/mrpc
    ${CMAKE_CURRENT_SOURCE_DIR}/service/nvs/mrpc
    ${CMAKE_CURRENT_SOURCE_DIR}/service/flash_if/mrpc
    ${CMAKE_CURRENT_SOURCE_DIR}/service/luna/mrpc
    ${CMAKE_CURRENT_SOURCE_DIR}/service/sysinfo/mrpc
    ${CMAKE_CURRENT_SOURCE_DIR}/service/ap_pm_lock/mrpc
    ${CMAKE_CURRENT_SOURCE_DIR}/service/pm/mrpc
    ${ARCS_HAL_LIB_PATH}/chip/${CHIP}/driver/private_include
    ${ARCS_HAL_LIB_PATH}/chip/${CHIP}/driver/spiflash
    ${ARCS_HAL_LIB_PATH}/chip/${CHIP}/rtos/rtos_al
    ${ARCS_HAL_LIB_PATH}/modules/rtos/portable/${BUILDTOOL}/non_secure
    ${ARCS_HAL_LIB_PATH}/chip/${CHIP}/ic_lock
    ${ARCS_HAL_LIB_PATH}/chip/${CHIP}/btos
)

if(DEFINED CONFIG_LWIP_VERSION)
    set(IPC_LWIP_VERSION_DIR "lwip-${CONFIG_LWIP_VERSION}")
    list(APPEND IPC_COMMON_INCLUDES
        ${ARCS_HAL_LIB_PATH}/chip/${CHIP}/lwip/${IPC_LWIP_VERSION_DIR}/port/include
        ${ARCS_HAL_LIB_PATH}/chip/${CHIP}/lwip/${IPC_LWIP_VERSION_DIR}/src/include
        ${ARCS_HAL_LIB_PATH}/chip/${CHIP}/lwip/${IPC_LWIP_VERSION_DIR}/src/include/compat/posix
        ${ARCS_HAL_LIB_PATH}/chip/${CHIP}/lwip/${IPC_LWIP_VERSION_DIR}/src/include/compat/stdc
        ${ARCS_HAL_LIB_PATH}/chip/${CHIP}/lwip/${IPC_LWIP_VERSION_DIR}/src/include/lwip/apps
        ${ARCS_HAL_LIB_PATH}/chip/${CHIP}/lwip/${IPC_LWIP_VERSION_DIR}/contrib/ports/rtos/include
    )
endif()

listenai_include_directories(${ARCS_HAL_LIB_PATH}/chip/${CHIP}/include/ipc)

if(CONFIG_ARCS_HAL_IPC)
    listenai_library_named(ipc)
    target_include_directories(ipc PRIVATE ${IPC_COMMON_INCLUDES})
    target_compile_options(ipc PRIVATE -include arcs_ap.h)
    listenai_compile_definitions(CFG_AMP_IPC=1)

    # Both images must use the same physical-hart receive queue layout.
    listenai_compile_definitions(
        IPC_HART0_RX_MSG_BUF_SIZE=${CONFIG_ARCS_HAL_IPC_HART0_RX_MSG_BUF_SIZE}
        IPC_HART1_RX_MSG_BUF_SIZE=${CONFIG_ARCS_HAL_IPC_HART1_RX_MSG_BUF_SIZE}
    )
    math(EXPR hart0_unaligned "${CONFIG_ARCS_HAL_IPC_HART0_RX_MSG_BUF_SIZE} % 4")
    math(EXPR hart1_unaligned "${CONFIG_ARCS_HAL_IPC_HART1_RX_MSG_BUF_SIZE} % 4")
    if(hart0_unaligned OR hart1_unaligned)
        message(FATAL_ERROR "IPC receive message sizes must be multiples of four")
    endif()
    if(CONFIG_ARCS_HAL_IPC_PRINT_WRITER AND CONFIG_ARCS_HAL_IPC_PRINT_READER)
        message(FATAL_ERROR "An IPC console endpoint cannot be both reader and writer")
    endif()
    foreach(feature HALT_BY_PEER_CORE HALT_PEER_CORE FLASH_AGENT PRINT_WRITER PRINT_READER WIFI_HOST WIFI_MAC)
        if(CONFIG_ARCS_HAL_IPC_${feature})
            listenai_compile_definitions(CFG_AMP_IPC_${feature}=1)
        endif()
    endforeach()
    if(CONFIG_ARCS_HAL_IPC_WIFI_HOST AND CONFIG_ARCS_HAL_IPC_WIFI_MAC)
        message(FATAL_ERROR "WiFi IPC host and MAC must reside on different cores")
    endif()
    if(CONFIG_ARCS_HAL_IPC_WIFI_HOST)
        listenai_compile_definitions(CFG_AMP_IPC_INDICATION=1)
        listenai_library_sources(service/wifi/ipc_wifi_host.c)
    endif()
    if(CONFIG_ARCS_HAL_IPC_WIFI_MAC)
        listenai_library_sources(service/wifi/ipc_wifi_mac.c)
    endif()
    listenai_library_sources(
        utils/ipc_utils.c utils/amp_shared.c
        core/ipc_core.c core/ipc_msg.c core/ipc_mem.c core/ipc_ep.c
        core/ipc_platform.c core/ipc_queue.c core/ipc_rx_task.c
        role/ipc_link.c service/ipc_mrpc_service.c service/event/ipc_event_fwd.c
    )
    if(CONFIG_ARCS_HAL_IPC_PRINT_READER)
        listenai_library_sources(debug/ipc_dbg_reader.c)
    endif()
    if(CONFIG_ARCS_HAL_IPC_PRINT_WRITER)
        listenai_library_sources(debug/ipc_dbg_writer.c)
    endif()
    foreach(side CLIENT SERVER)
        string(TOLOWER ${side} side_lower)
        if(CONFIG_ARCS_HAL_IPC_MRPC_${side})
            listenai_compile_definitions(CFG_AMP_IPC_MRPC_${side}=1)
            listenai_library_sources(mrpc/mrpc_${side_lower}.c)
        endif()
        foreach(service WIFI LWIP BT BT_C2H NVS FLASH_IF SYSINFO PM LUNA AP_PM_LOCK)
            if(CONFIG_ARCS_HAL_IPC_MRPC_${side}_${service})
                string(TOLOWER ${service} service_lower)
                listenai_compile_definitions(CFG_AMP_IPC_MRPC_${side}_${service}=1)
                listenai_library_sources(service/${service_lower}/mrpc/mrpc_${service_lower}_api_${side_lower}.c)
            endif()
        endforeach()
    endforeach()
    if(CONFIG_ARCS_HAL_IPC_MRPC_CLIENT_FLASH_IF)
        listenai_compile_definitions(CFG_FLASH_IF=1)
    endif()
    listenai_library_compile_options_ifdef(CONFIG_ARCS_HAL_WARNING_DISABLE PRIVATE -w)
else()
    target_include_directories(${LISTENAI_CURRENT_LIBRARY} PRIVATE ${IPC_STUB_INCLUDES})
    listenai_library_sources(utils/ipc_utils_stub.c)
endif()
