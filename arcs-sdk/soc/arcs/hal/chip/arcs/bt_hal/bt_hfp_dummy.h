/**
 ****************************************************************************************
 *
 * @file bt_hfp_dummy.h
 *
 * @brief HFP source call-state dummy controls.
 *
 ****************************************************************************************
 */

#ifndef BT_HFP_DUMMY_H_
#define BT_HFP_DUMMY_H_

#include <stdbool.h>
#include <stdint.h>

#include "bt_stack_cfg.h"

#if (BT_HFP_CALL_SOURCE_DUMMY || BT_CALL_SCO_SEND_DUMMY)
void bt_hfp_dummy_set_call_active(bool active);
bool bt_hfp_dummy_is_call_active(void);
bool bt_hfp_dummy_is_ringing(void);
bool bt_hfp_dummy_is_audio_active(void);
void bt_hfp_dummy_reset_media_state(void);
void bt_hfp_dummy_audio_start_ind(void);
void bt_hfp_dummy_audio_stop_ind(void);
void bt_hfp_dummy_call_release_ind(uint8_t conidx);
bool bt_hfp_dummy_handle_media(uint8_t conidx, uint8_t pkt_sta, uint16_t len, uint8_t *data);
#endif

#if BT_HFP_CALL_SOURCE_DUMMY
bool bt_hfp_dummy_ring_current(void);
bool bt_hfp_dummy_answer_current(void);
bool bt_hfp_dummy_hangup_current(void);
bool bt_hfp_dummy_request_audio(uint8_t conidx, uint8_t codec_type);
void bt_hfp_dummy_audio_start_failed_ind(uint8_t conidx, uint8_t codec_type,
                                         uint16_t status);
#endif

#endif // BT_HFP_DUMMY_H_
