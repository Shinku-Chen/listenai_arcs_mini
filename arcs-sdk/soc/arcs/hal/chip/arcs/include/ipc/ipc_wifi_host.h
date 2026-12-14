/**
 ****************************************************************************************
 *
 * @file ipc_wifi_host.h
 *
 *
 * Copyright (C) ListenAI 2025
 *
 ****************************************************************************************
 */

#ifndef _IPC_WIFI_HOST_H_
#define _IPC_WIFI_HOST_H_

#include <stdint.h>

#include "ipc_wifi_shared.h"

struct ipc_wifi_host_ops
{
    void (*tx_data_cfm)(void *data, uint32_t status);
    void (*rx_data)(void *data);
};

int32_t ipc_wifi_host_init(const struct ipc_wifi_host_ops *ops);
int32_t ipc_wifi_host_rxcfm_push(void *data, uint32_t size);
int32_t ipc_wifi_host_tx_push(void *data, uint32_t size);

#endif
