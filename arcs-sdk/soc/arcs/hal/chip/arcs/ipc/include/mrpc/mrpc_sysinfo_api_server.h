#ifndef __MRPC_SYSINFO_API_SERVER_H__
#define __MRPC_SYSINFO_API_SERVER_H__

#include "mrpc_types.h"

typedef enum
{
    MRPC_MSG_ID_SYSINFO_START = MRPC_SERVICE_TYPE_SYSINFO << 24,
    MRPC_MSG_ID_LS_READ_TEMP_VOLTAGE,
    MRPC_MSG_ID_LS_GET_MAC_FROM_NVS,
    MRPC_MSG_ID_LS_GET_MAC_CUSTOMIZED,
    MRPC_MSG_ID_SYSINFO_MAX
} ipc_msg_id_sysinfo_t;

extern mrpc_msg_handler_t mrpc_msg_sysinfo_handlers[MRPC_MSG_ID_SYSINFO_MAX - MRPC_MSG_ID_SYSINFO_START];

#endif