#ifndef __MRPC_TEST_RSP_API_MSG_H__
#define __MRPC_TEST_RSP_API_MSG_H__
#include <stdio.h>
#include <stdint.h>
#include <lwip/opt.h>
#include <lwip/pbuf.h>
#include <lwip/netif.h>
#include "ls_err.h"
#include "ls_wifi_type.h"
#include "mrpc.h"
#include "ipc_test_internal.h"

typedef struct
{
    struct mrpc_req_msg hdr;
    struct ipc_ep * mrpc_ep;
    struct cfg_ipc_echo echo_req;
} mrpc_test_rsp_echo_req_t;

typedef struct
{
    struct mrpc_resp_msg hdr;
    struct cfg_ipc_echo_resp echo_resp;
} mrpc_test_rsp_echo_resp_t;

#endif //__MRPC_TEST_RSP_API_MSG_H__