#ifndef BT_TASK_DISPATCH_H_
#define BT_TASK_DISPATCH_H_

#include "btos_def.h"
#include "bt_os_task.h"

typedef enum {
    BT_TASK_EVENT_NOT_HANDLED = 0,
    BT_TASK_EVENT_HANDLED = 1,
} bt_task_event_result_t;

/* Return whether the event was consumed by the domain. */
bt_task_event_result_t bt_task_control_handle(const btos_event_t *event, uint8_t *msg_free);
bt_task_event_result_t bt_task_ble_handle(const btos_event_t *event, uint8_t *msg_free);
bt_task_event_result_t bt_task_classic_handle(const btos_event_t *event, uint8_t *msg_free);
bt_task_event_result_t bt_task_le_audio_handle(const btos_event_t *event, uint8_t *msg_free);

#endif
