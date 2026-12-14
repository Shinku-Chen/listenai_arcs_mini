/**
 ****************************************************************************************
 *
 * @file ipc_mrpc_service.c
 *
 * @brief Built-in IPC MRPC service registration.
 *
 * Copyright (C) ListenAI 2026
 *
 ****************************************************************************************
 */

#include <stdint.h>
#include <stddef.h>
#include "ipc_mrpc_service.h"

#ifdef CFG_AMP_IPC_MRPC_SERVER_AP_PM_LOCK
#include "mrpc_ap_pm_lock_api_server.h"
#endif
#ifdef CFG_AMP_IPC_MRPC_SERVER_LWIP
#include "mrpc_lwip_api_server.h"
#endif
#ifdef CFG_AMP_IPC_MRPC_SERVER_NVS
#include "mrpc_nvs_api_server.h"
#endif
#ifdef CFG_AMP_IPC_MRPC_SERVER_FLASH_IF
#include "mrpc_flash_if_api_server.h"
#endif
#ifdef CFG_AMP_IPC_MRPC_SERVER_SYSINFO
#include "mrpc_sysinfo_api_server.h"
#endif
#ifdef CFG_AMP_IPC_MRPC_SERVER_BT_C2H
#include "mrpc_bt_c2h_api_server.h"
#endif
#ifdef CFG_AMP_IPC_MRPC_SERVER_WIFI
#include "mrpc_wifi_api_server.h"
#endif
#ifdef CFG_AMP_IPC_MRPC_SERVER_BT
#include "mrpc_bt_api_server.h"
#endif
#ifdef CFG_AMP_IPC_MRPC_SERVER_PM
#include "mrpc_pm_api_server.h"
#endif
#ifdef CFG_AMP_IPC_MRPC_SERVER_LUNA
#include "mrpc_luna_api_server.h"
#endif
#ifdef CFG_AMP_IPC_BUS
#include "ipc_bus.h"
#endif

struct ipc_mrpc_builtin_service
{
    int32_t type;
    mrpc_msg_handler_t *handlers;
    int32_t total;
};

#define IPC_MRPC_BUILTIN_SERVICE(upper, lower) \
    { MRPC_SERVICE_TYPE_##upper, mrpc_msg_##lower##_handlers, \
      MRPC_MSG_ID_##upper##_MAX - MRPC_MSG_ID_##upper##_START },


static const struct ipc_mrpc_builtin_service ipc_mrpc_builtin_services[] =
{
#ifdef CFG_AMP_IPC_MRPC_SERVER_WIFI
    IPC_MRPC_BUILTIN_SERVICE(WIFI, wifi)
#endif
#ifdef CFG_AMP_IPC_MRPC_SERVER_LWIP
    IPC_MRPC_BUILTIN_SERVICE(LWIP, lwip)
#endif
#ifdef CFG_AMP_IPC_MRPC_SERVER_BT
    IPC_MRPC_BUILTIN_SERVICE(BT, bt)
#endif
#ifdef CFG_AMP_IPC_MRPC_SERVER_BT_C2H
    IPC_MRPC_BUILTIN_SERVICE(BT_C2H, bt_c2h)
#endif
#ifdef CFG_AMP_IPC_MRPC_SERVER_NVS
    IPC_MRPC_BUILTIN_SERVICE(NVS, nvs)
#endif
#ifdef CFG_AMP_IPC_MRPC_SERVER_FLASH_IF
    IPC_MRPC_BUILTIN_SERVICE(FLASH_IF, flash_if)
#endif
#ifdef CFG_AMP_IPC_MRPC_SERVER_SYSINFO
    IPC_MRPC_BUILTIN_SERVICE(SYSINFO, sysinfo)
#endif
#ifdef CFG_AMP_IPC_MRPC_SERVER_PM
    IPC_MRPC_BUILTIN_SERVICE(PM, pm)
#endif
#ifdef CFG_AMP_IPC_MRPC_SERVER_LUNA
    IPC_MRPC_BUILTIN_SERVICE(LUNA, luna)
#endif
#ifdef CFG_AMP_IPC_MRPC_SERVER_AP_PM_LOCK
    IPC_MRPC_BUILTIN_SERVICE(AP_PM_LOCK, ap_pm_lock)
#endif
    { 0, NULL, 0 }
};

int32_t ipc_mrpc_register_services(struct mrpc_server_env *server)
{
    const struct ipc_mrpc_builtin_service *svc;
    int32_t ret = 0;

    if (server == NULL)
        return -1;

    for (svc = ipc_mrpc_builtin_services; svc->handlers != NULL; svc++)
        ret |= mrpc_service_register(server, svc->type, svc->handlers, svc->total);

    return ret;
}

#ifdef CFG_AMP_IPC_BUS
int32_t ipc_mrpc_register_bus_service(struct mrpc_server_env *server)
{
    if (server == NULL)
        return -1;

    return mrpc_service_register(server, MRPC_SERVICE_TYPE_IPC_BUS, ipc_bus_mrpc_handlers, IPC_BUS_MRPC_HANDLER_NUM);
}

int32_t ipc_mrpc_init_bus_client(void)
{
    return ipc_bus_mrpc_client_init();
}
#endif
