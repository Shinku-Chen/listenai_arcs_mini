/*
 * bt_ipc_api.h
 *
 *  bt ipc function
 */

/*
 * INCLUDES
 ****************************************************************************************
 */

#include "string.h"
#include "ls_event.h"
#include "ls_bt_type.h"
#include "bt_ctrl_at.h"
#include "btos_def.h"


/*
 * LOCAL FUNCTIONS DECLARATION
 ****************************************************************************************
 */


/*
 * GLOBAL VARIABLES
 ****************************************************************************************
 */


/*
 * GLOBAL FUNCTIONS
 ****************************************************************************************
 */

ls_err_t btos_send_at_evt_api(btos_task_id task_id, uint16_t msg_id, void *msg_body, uint32_t msg_body_len, TickType_t time_out);
ls_err_t bt_ctrl_set_api(uint16_t cmd_id, uint8_t *param, uint32_t param_len);
ls_err_t bt_ctrl_get_api(uint16_t cmd_id, bt_ctrl_rsp_t *rsp);
ls_err_t bt_set_task_priority_api(btos_task_id task_id, btos_prio priority);

ls_err_t cp_btos_malloc_api(void **buffer_ptr, uint32_t size);
ls_err_t cp_btos_free_api(void **ptr);
