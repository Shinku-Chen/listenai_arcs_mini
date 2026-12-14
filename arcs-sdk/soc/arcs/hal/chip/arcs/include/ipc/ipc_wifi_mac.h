/**
 ****************************************************************************************
 *
 * @file ipc_wifi_mac.h
 *
 *
 * Copyright (C) ListenAI 2025
 *
 ****************************************************************************************
 */

#ifndef _IPC_WIFI_MAC_H_
#define _IPC_WIFI_MAC_H_

#include <stdint.h>

#include "ipc_wifi_shared.h"

struct ipc_wifi_mac_ops
{
    int32_t (*tx)(void *ecb, void *param);
    int32_t (*rx_cfm)(void *ecb, void *param);
};

int32_t ipc_wifi_mac_init(const struct ipc_wifi_mac_ops *ops);
int32_t ipc_wifi_mac_rxbuf_check(void);
int32_t ipc_wifi_mac_rxdesc_push(void *data, int32_t size);
int32_t ipc_wifi_mac_txcfm_push(void *data, int32_t size);

#endif
