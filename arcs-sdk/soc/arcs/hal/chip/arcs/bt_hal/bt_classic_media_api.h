/**
 ****************************************************************************************
 *
 * @file bt_classic_media_api.h
 *
 * @brief Classic media (A2DP/AVRCP) API.
 *
 * Copyright (C) ListenAI 2020-2099
 *
 *
 ****************************************************************************************
 */

#ifndef BT_CLASSIC_MEDIA_API_H_
#define BT_CLASSIC_MEDIA_API_H_

/*
 * INCLUDE FILES
 ****************************************************************************************
 */
#include <stdbool.h>

#include "bt_arch_config.h"
#include "bt_a2dp.h"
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
void bt_stack_a2dp_enable(bt_a2dp_cfg_t *a2dp_cfg);
uint8_t bt_stack_a2dp_send_start(uint8_t conidx, uint8_t codec, uint8_t ch, uint16_t sample_rate);
void bt_stack_a2dp_send_stop(uint8_t conidx, uint8_t status);
void bt_stack_a2dp_send_data(uint8_t conidx, uint8_t frame_num, uint16_t seq, uint16_t len, uint8_t *data);
bool bt_stack_a2dp_send_media_to_peer(uint8_t conidx, uint8_t frame_num, uint16_t len, uint8_t *data);
/* BT task only; external callers must use the queued entry above. */
bool bt_stack_a2dp_send_media_handle(uint8_t conidx, uint8_t frame_num, uint16_t len, uint8_t *data);
/* Coalesce asynchronous exit requests until the GAP completion arrives. */
void bt_stack_a2dp_exit_sniff(uint8_t conidx);
void bt_stack_a2dp_exit_sniff_complete(uint8_t conidx);
void bt_stack_a2dp_send_media_complete(uint8_t conidx, uint8_t *data, uint16_t status);
void bt_stack_a2dp_tx_pending_reset(void);
uint16_t bt_stack_a2dp_tx_pending_get(void);
void bt_stack_a2dp_caps_set(uint8_t role, bt_a2dp_meida_caps_cfg_t *caps_cfg);
void bt_stack_a2dp_connection_update(uint8_t conidx, bool connected);
void bt_stack_avrcp_volume_apply(uint8_t conidx, uint8_t volume);
void bt_stack_avrcp_local_volume_set(uint8_t conidx, uint8_t volume);
void bt_stack_avrcp_playback_apply(uint8_t conidx, uint8_t key_id);
void bt_stack_avrcp_local_play_status_set(uint8_t conidx, uint8_t play_status);

/// @} BT STACK
#endif // BT_CLASSIC_MEDIA_API_H_
