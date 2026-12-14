#include "bt_task_dispatch.h"
#include "bt_stack_cfg.h"
#include "bt_le_audio.h"

#if LEA_PRESENT
bt_task_event_result_t bt_task_le_audio_handle(const btos_event_t *event, uint8_t *msg_free)
{
    (void)msg_free;
    bt_task_event_result_t result = BT_TASK_EVENT_HANDLED;
    if (event == NULL || event->msg_body == NULL) {
        return BT_TASK_EVENT_NOT_HANDLED;
    }
    switch (event->msg_body->msg_id) {
    case BT_OS_LEA_SCAN_EVT:
        break;
    case BT_OS_LEA_BMR_START_EVT:
        bt_lea_bmr_start(event->msg_body->param_len == 0x06 ? event->msg_body->param : NULL);
        break;
    case BT_OS_LEA_BMR_STOP_EVT:
        bt_lea_bmr_stop();
        break;
    case BT_OS_LEA_UMR_START_EVT:
        bt_lea_umr_start(event->msg_body->param_len == 0x06 ? event->msg_body->param : NULL);
        break;
    case BT_OS_LEA_UMR_STOP_EVT:
        bt_lea_umr_stop();
        break;
    default:
        result = BT_TASK_EVENT_NOT_HANDLED;
        break;
    }
    return result;
}
#endif
