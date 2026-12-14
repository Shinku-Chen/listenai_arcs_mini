#ifndef __MRPC_TEST_REQ_API_MSG_H__
#define __MRPC_TEST_REQ_API_MSG_H__
#include <stdio.h>
#include <stdint.h>
#include "ls_err.h"
#include "ls_wifi_type.h"
#include "ipc_ep.h"
#include "mrpc.h"
#include "ipc_test_internal.h"

typedef struct
{
    struct mrpc_req_msg hdr;
    struct ipc_ep * mrpc_ep;
    struct cfg_ipc_echo echo_req;
} mrpc_test_req_echo_req_t;

typedef struct
{
    struct mrpc_resp_msg hdr;
    struct cfg_ipc_echo_resp echo_resp;
} mrpc_test_req_echo_resp_t;

typedef struct
{
    struct mrpc_req_msg hdr;
    struct ipc_ep mrpc_ep;
    struct ipc_test_param conf;
} mrpc_test_req_start_responder_req_t;

typedef struct
{
    struct mrpc_resp_msg hdr;
} mrpc_test_req_start_responder_resp_t;

typedef struct
{
    struct mrpc_req_msg hdr;
    struct ipc_ep mrpc_ep;
} mrpc_test_req_stop_responder_req_t;

typedef struct
{
    struct mrpc_resp_msg hdr;
} mrpc_test_req_stop_responder_resp_t;

#endif //__MRPC_TEST_REQ_API_MSG_H__