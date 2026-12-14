/**
 ****************************************************************************************
 *
 * @file bt_classic_call_api.h
 *
 * @brief Classic call (HFP/SCO) API.
 *
 * Copyright (C) ListenAI 2020-2099
 *
 *
 ****************************************************************************************
 */

#ifndef BT_CLASSIC_CALL_API_H_
#define BT_CLASSIC_CALL_API_H_

/*
 * INCLUDE FILES
 ****************************************************************************************
 */
#include <stdbool.h>

#include "bt_arch_config.h"
#include "os_task_init.h"
#if (BT_STACK_PRESENT && BT_CALL_PRESENT)
#include "bt_hfp.h"
#endif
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
#if (BT_STACK_PRESENT && BT_CALL_PRESENT)
void bt_stack_hfp_enable(bt_hfp_cfg_t *cfg);
uint8_t bt_stack_hfp_send_start(uint8_t conidx, uint8_t codec);
void bt_stack_hfp_send_stop(uint8_t conidx, uint8_t status);
void bt_stack_hfp_send_data(uint8_t conidx, uint8_t pkt_sta, uint16_t len, uint8_t *data);
bool bt_stack_hfp_send_media_to_peer(uint8_t conidx, uint16_t len, uint8_t *data);
/* BT task only; external callers must use the queued entry above. */
void bt_stack_hfp_send_media_handle(uint8_t conidx, uint16_t len, uint8_t *data);
void bt_stack_hfp_send_media_complete(uint8_t conidx, uint8_t status, uint8_t *data);
void bt_stack_hfp_tx_pending_reset(void);
uint16_t bt_stack_hfp_tx_pending_get(void);
void bt_stack_hfp_volume_apply(uint8_t conidx, uint8_t volume);
void bt_stack_hfp_local_ring(uint8_t enable);
bool bt_stack_hfp_call_add_audio(uint8_t conidx, uint8_t codec_type);
bool bt_stack_hfp_call_remove_audio(uint8_t conidx, uint8_t reason);
#endif

/// @} BT STACK
#endif // BT_CLASSIC_CALL_API_H_
