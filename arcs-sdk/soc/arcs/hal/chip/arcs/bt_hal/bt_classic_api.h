/**
 ****************************************************************************************
 *
 * @file bt_classic_api.h
 *
 * @brief Header file - BT STACK INTERFACE.
 *
 * Copyright (C) ListenAI 2020-2099
 *
 *
 ****************************************************************************************
 */

#ifndef BT_CLASSIC_API_H_
#define BT_CLASSIC_API_H_

/*
 * INCLUDE FILES
 ****************************************************************************************
 */
#include "os_task_init.h"
#include "bt_os_task.h"

/*
 * DEFINES
 ****************************************************************************************
 */


/*
 * ENUMERATIONS
 ****************************************************************************************
 */

/*
 * GLOBAL VARIABLE DECLARATIONS
 ****************************************************************************************
 */
void bt_stack_classic_cfg_enable(uint16_t status);
bool bt_stack_classic_connected(void);
void bt_stack_bt_inquiry(uint8_t disc_mode, uint8_t max_count);
void bt_stack_bt_inquiry_ex(uint8_t disc_mode, uint8_t max_count, uint8_t inq_len);
void bt_stack_bt_scan(uint8_t scan_en);
void bt_stack_bt_connect(gap_bdaddr_t addr, uint16_t type, uint16_t clk_off, uint8_t page_scan_rep_mode);
void bt_stack_bt_connect_cancel(void);
void bt_stack_bt_disconnect(uint8_t conidx, uint8_t reason);
void bt_stack_bt_inquiry_stop(void);
/// @} BT STACK
#endif // BT_CLASSIC_API_H_
