#ifndef __MRPC_TEST_REQ_API_SERVER_H__
#define __MRPC_TEST_REQ_API_SERVER_H__

#include "mrpc_types.h"

typedef enum
{
    MRPC_MSG_ID_TEST_REQ_START = MRPC_SERVICE_TYPE_TEST_REQ << 24,
    MRPC_MSG_ID_TEST_REQ_ECHO,
    MRPC_MSG_ID_TEST_REQ_START_RESPONDER,
    MRPC_MSG_ID_TEST_REQ_STOP_RESPONDER,
    MRPC_MSG_ID_TEST_REQ_MAX
} ipc_msg_id_test_req_t;

extern mrpc_msg_handler_t mrpc_msg_test_req_handlers[MRPC_MSG_ID_TEST_REQ_MAX - MRPC_MSG_ID_TEST_REQ_START];

#endif