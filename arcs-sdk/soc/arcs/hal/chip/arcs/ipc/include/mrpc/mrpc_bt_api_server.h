#ifndef __MRPC_BT_API_SERVER_H__
#define __MRPC_BT_API_SERVER_H__

#include "mrpc_types.h"

typedef enum
{
    MRPC_MSG_ID_BT_START = MRPC_SERVICE_TYPE_BT << 24,
    MRPC_MSG_ID_BT_CTRL_SET_API,
    MRPC_MSG_ID_BT_CTRL_GET_API,
    MRPC_MSG_ID_BT_SET_TASK_PRIORITY_API,
    MRPC_MSG_ID_BT_MAX
} ipc_msg_id_bt_t;

extern mrpc_msg_handler_t mrpc_msg_bt_handlers[MRPC_MSG_ID_BT_MAX - MRPC_MSG_ID_BT_START];

#endif