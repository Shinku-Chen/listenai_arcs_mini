#ifndef __MRPC_TEST_REQ_API_CLIENT_H__
#define __MRPC_TEST_REQ_API_CLIENT_H__

ls_err_t test_req_echo(struct ipc_ep * mrpc_ep, struct cfg_ipc_echo * echo_req, struct cfg_ipc_echo_resp * echo_resp);

ls_err_t test_req_start_responder(struct ipc_ep * mrpc_ep, struct ipc_test_param * conf);

ls_err_t test_req_stop_responder(struct ipc_ep * mrpc_ep);


#endif