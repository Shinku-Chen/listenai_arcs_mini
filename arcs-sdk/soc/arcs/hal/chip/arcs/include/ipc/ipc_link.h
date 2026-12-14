/**
 ****************************************************************************************
 *
 * @file ipc_link.h
 *
 * @brief The IPC link between the two cores.
 *
 * One API for both cores. Which physical core this build runs on comes from
 * BOOT_HARTID, and which services it provides comes from the CFG_AMP_IPC_*
 * feature switches; neither the application nor this header has a notion of a
 * master or a slave.
 *
 * Copyright (C) ListenAI 2023
 *
 ****************************************************************************************
 */

#ifndef _IPC_LINK_H_
#define _IPC_LINK_H_

#include <stdbool.h>
#include <stdint.h>

#include "ipc_types.h"
#include "ipc_config.h"
#include "ipc_shared.h"
#include "ipc_utils.h"

#define IPC_MSG_MGMT

/* Longest message this core can send, i.e. what fits in the peer's queue. */
#ifdef IPC_MSG_SEGMENT
#define IPC_MSG_BUFFER_SIZE          (IPC_REMOTE_RX_MSG_BUF_SIZE * IPC_MSG_SEGMENT_MAX)
#else
#define IPC_MSG_BUFFER_SIZE          IPC_REMOTE_RX_MSG_BUF_SIZE
#endif



/**
 * Bring up this core's end of the link.
 *
 * The shared region must already be initialized - by this core through
 * ipc_mem_init(), or by the peer before this core starts. The core that called
 * ipc_mem_init() also publishes the config area once the link is up.
 */
int32_t ipc_link_init(void);

struct ipc_ep* ipc_link_ep_register(uint32_t ep_idx, ipc_ep_handler_t handler, void *arg);
int32_t ipc_link_send_msg(struct ipc_ep *ep, void *data, uint32_t len, void *resp);
int32_t ipc_link_msg_push(uint32_t chan, uint32_t ep_idx, int32_t len, void *data);

/** Whether the peer has signalled IPC_SIG_LINKUP. */
bool ipc_link_is_up(void);
bool ipc_link_wait_up(uint32_t timeout_ms);

/* Transport services, independent of the network LINKUP notification. */
bool ipc_link_wait_services_ready(uint32_t timeout_ms);

#ifdef CFG_AMP_IPC_PRINT_WRITER
/* Forward this core's console output to the core that owns the UART. */
int32_t ipc_link_printf(char *string, int32_t len);
void ipc_link_putchar(char c);
#endif

#endif
