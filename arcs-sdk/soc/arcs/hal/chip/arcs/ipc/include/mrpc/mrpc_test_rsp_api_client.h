#ifndef __MRPC_TEST_RSP_API_CLIENT_H__
#define __MRPC_TEST_RSP_API_CLIENT_H__

ls_err_t test_rsp_echo(struct ipc_ep * mrpc_ep, struct cfg_ipc_echo * echo_req, struct cfg_ipc_echo_resp * echo_resp);


#endif