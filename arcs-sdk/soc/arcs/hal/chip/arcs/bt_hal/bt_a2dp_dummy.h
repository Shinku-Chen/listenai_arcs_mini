/**
 ****************************************************************************************
 *
 * @file bt_a2dp_dummy.h
 *
 * @brief A2DP source music dummy sender.
 *
 ****************************************************************************************
 */

#ifndef BT_A2DP_DUMMY_H_
#define BT_A2DP_DUMMY_H_

#include <stdbool.h>
#include <stdint.h>

#include "bt_stack_cfg.h"

#if BT_MUSIC_SOURCE_SEND_DUMMY
bool bt_music_dummy_start(uint8_t conidx);
bool bt_music_dummy_start_current(void);
void bt_music_dummy_a2dp_start_ind(uint8_t conidx);
void bt_music_dummy_a2dp_stop_ind(void);
void bt_music_dummy_stop(void);
bool bt_music_dummy_is_running(void);
#endif

#endif // BT_A2DP_DUMMY_H_
