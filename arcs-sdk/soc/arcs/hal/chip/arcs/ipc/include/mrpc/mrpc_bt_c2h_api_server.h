#ifndef __MRPC_BT_C2H_API_SERVER_H__
#define __MRPC_BT_C2H_API_SERVER_H__

#include "mrpc_types.h"

typedef enum
{
    MRPC_MSG_ID_BT_C2H_START = MRPC_SERVICE_TYPE_BT_C2H << 24,
    MRPC_MSG_ID_CP_BTOS_MALLOC_API,
    MRPC_MSG_ID_CP_BTOS_FREE_API,
    MRPC_MSG_ID_BT_C2H_MAX
} ipc_msg_id_bt_c2h_t;

extern mrpc_msg_handler_t mrpc_msg_bt_c2h_handlers[MRPC_MSG_ID_BT_C2H_MAX - MRPC_MSG_ID_BT_C2H_START];

#endif