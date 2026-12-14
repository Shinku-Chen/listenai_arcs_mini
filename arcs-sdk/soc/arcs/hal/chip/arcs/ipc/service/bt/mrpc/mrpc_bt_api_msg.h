#ifndef __MRPC_BT_API_MSG_H__
#define __MRPC_BT_API_MSG_H__
#include <stddef.h>    // standard definitions
#include <stdint.h>    // standard integer definition
#include <stdbool.h>   // boolean definition
#include "ls_err.h"
#include "ls_bt_type.h"
#include "mrpc.h"
#include "btos_def.h"
#include "bt_ipc_api.h"
#include "bt_ctrl_at.h"

typedef struct
{
    struct mrpc_req_msg hdr;
    uint16_t cmd_id;
    uint8_t * param;
    uint32_t param_len;
    uint8_t data_buffer[];
} mrpc_bt_ctrl_set_api_req_t;

typedef struct
{
    struct mrpc_resp_msg hdr;
} mrpc_bt_ctrl_set_api_resp_t;

typedef struct
{
    struct mrpc_req_msg hdr;
    uint16_t cmd_id;
} mrpc_bt_ctrl_get_api_req_t;

typedef struct
{
    struct mrpc_resp_msg hdr;
    bt_ctrl_rsp_t rsp;
} mrpc_bt_ctrl_get_api_resp_t;

typedef struct
{
    struct mrpc_req_msg hdr;
    btos_task_id task_id;
    btos_prio priority;
} mrpc_bt_set_task_priority_api_req_t;

typedef struct
{
    struct mrpc_resp_msg hdr;
} mrpc_bt_set_task_priority_api_resp_t;

#endif //__MRPC_BT_API_MSG_H__