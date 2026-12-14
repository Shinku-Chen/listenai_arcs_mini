#ifndef __MRPC_BT_API_CLIENT_H__
#define __MRPC_BT_API_CLIENT_H__

ls_err_t bt_ctrl_set_api(uint16_t cmd_id, uint8_t * param, uint32_t param_len);

ls_err_t bt_ctrl_get_api(uint16_t cmd_id, bt_ctrl_rsp_t * rsp);

ls_err_t bt_set_task_priority_api(btos_task_id task_id, btos_prio priority);


#endif