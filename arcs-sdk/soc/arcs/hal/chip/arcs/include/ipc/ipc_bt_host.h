/**
 ****************************************************************************************
 *
 * @file ipc_bt_host.h
 *
 * @brief BT HCI IPC transport - BT host side API.
 *
 * Copyright (C) ListenAI 2025
 *
 ****************************************************************************************
 */
#ifndef _IPC_BT_HOST_H_
#define _IPC_BT_HOST_H_

#include "ipc_bt_hci.h"

int32_t ipc_bt_host_init(void);
int32_t ipc_bt_host_h2c_send(const uint8_t *data, uint16_t len);
uint8_t ipc_bt_host_free_buf(uint8_t *msg);
void ipc_bt_host_deinit(void);
const struct bt_ipc_stats *ipc_bt_host_get_stats(void);

#endif
