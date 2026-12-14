/**
 ****************************************************************************************
 *
 * @file ipc.h
 *
 * @brief IPC module.
 *
 * Copyright (C) ListenAI 2025
 *
 ****************************************************************************************
 */
#ifndef _IPC_H_
#define _IPC_H_

/*
 * INCLUDE FILES
 ****************************************************************************************
 */
#include <stdbool.h>
#include <stdint.h>

#include "ipc_link.h"

void ipc_send_signal(uint32_t event);
void ipc_stats_dump(void);

/*
 * Runtime IPC log threshold, one of IPC_LOG_* in ipc_types.h.
 *
 * ipc_log_level_set() clamps to IPC_LOG_LEVEL_MAX: anything above it was
 * never compiled, so it cannot be turned on afterwards.
 */
void ipc_log_level_set(uint32_t level);
uint32_t ipc_log_level_get(void);
const char *ipc_log_level_name(uint32_t level);

#endif
