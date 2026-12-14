/**
 ****************************************************************************************
 *
 * @file mrpc_types.h
 *
 * @brief Public MRPC service IDs and handler types.
 *
 * Copyright (C) ListenAI 2026
 *
 ****************************************************************************************
 */
#ifndef _MRPC_TYPES_H_
#define _MRPC_TYPES_H_

#include <stdint.h>

enum
{
    MRPC_SERVICE_TYPE_WIFI     = 0,
    MRPC_SERVICE_TYPE_LWIP     = 1,
    MRPC_SERVICE_TYPE_BT       = 2,
    MRPC_SERVICE_TYPE_BT_C2H   = 3,
    MRPC_SERVICE_TYPE_TEST_REQ = 4,
    MRPC_SERVICE_TYPE_TEST_RSP = 5,
    MRPC_SERVICE_TYPE_NVS      = 6,
    MRPC_SERVICE_TYPE_FLASH_IF = 7,
    MRPC_SERVICE_TYPE_SYSINFO  = 8,
    MRPC_SERVICE_TYPE_PM       = 9,
    MRPC_SERVICE_TYPE_LUNA     = 10,
    MRPC_SERVICE_TYPE_IPC_BUS  = 11,
    /* Product extension: identical on AP and CP; built-ins occupy 0..11. */
    MRPC_SERVICE_TYPE_AP_PM_LOCK = 12,
    MRPC_SERVICE_TYPE_MAX      = 13
};

struct mrpc_resp_msg;
typedef void (*mrpc_msg_handler_t)(void *msg,
                                   struct mrpc_resp_msg *resp_msg,
                                   uint32_t resp_buf_len);

#endif
