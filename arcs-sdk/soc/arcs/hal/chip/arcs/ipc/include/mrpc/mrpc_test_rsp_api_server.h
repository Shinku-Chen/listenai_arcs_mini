#ifndef __MRPC_TEST_RSP_API_SERVER_H__
#define __MRPC_TEST_RSP_API_SERVER_H__

#include "mrpc_types.h"

typedef enum
{
    MRPC_MSG_ID_TEST_RSP_START = MRPC_SERVICE_TYPE_TEST_RSP << 24,
    MRPC_MSG_ID_TEST_RSP_ECHO,
    MRPC_MSG_ID_TEST_RSP_MAX
} ipc_msg_id_test_rsp_t;

extern mrpc_msg_handler_t mrpc_msg_test_rsp_handlers[MRPC_MSG_ID_TEST_RSP_MAX - MRPC_MSG_ID_TEST_RSP_START];

#endif