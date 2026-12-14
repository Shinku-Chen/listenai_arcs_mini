/**
 ****************************************************************************************
 *
 * @file bt_task_control.c
 *
 * @brief Controller side handling of BT task events.
 *
 * In an IPC build the atcmd module lives on the host (CP) core only. AT commands that
 * have to be executed by the controller are forwarded to the controller (AP) BT task by
 * btos_send_at_evt_api() as a BT_OS_AT_SEND_EVT message, and this file is what decodes
 * them there. It therefore must not depend on anything from chip/${CHIP}/atcmd; the
 * identifiers and payloads it needs come from bt_ctrl_at.h instead.
 *
 * bt_task_control_handle() runs before bt_task_public_handle() in the dispatch chain, and
 * both BT_CFG_LOCAL_HOST and BT_CFG_LOCAL_CONTROLLER default to 1 (single core, dual
 * role). Any AT identifier that is not executed here must therefore be reported as
 * BT_TASK_EVENT_NOT_HANDLED so that it still reaches bt_at_cmd_msg_handle() on a build
 * where the host is present.
 *
 ****************************************************************************************
 */

/*
 * INCLUDE FILES
 ****************************************************************************************
 */

#include <stdint.h>

#include "log_print.h"

#include "bt_config.h"          /* BT_EMB_PRESENT / BLE_EMB_PRESENT */
#include "bt_stack_cfg.h"
#include "bt_task_dispatch.h"
#include "bt_service.h"
#include "bt_os_task.h"
#include "bt_ctrl_at.h"

/**
 * BT_EMB_PRESENT / BLE_EMB_PRESENT come from the target's bt_config.h, reachable through
 * the -I src/${APP_PATH} of this module. They decide whether the commands below are
 * compiled in at all, and the host side no longer has a copy of them, so a build that
 * failed to pick that header up would silently drop every controller AT command instead
 * of failing. Make that case a build error.
 */
#if !defined(BT_EMB_PRESENT) && !defined(BLE_EMB_PRESENT)
#error "bt_task_control.c: bt_config.h was not picked up, controller AT commands would be dropped"
#endif

/*
 * FUNCTION DECLARATIONS
 ****************************************************************************************
 */

#if (BT_EMB_PRESENT || BLE_EMB_PRESENT)
extern void rf_start_test_tone(uint16_t channel, uint8_t power);
extern void rf_stop_test_tone(void);
extern void rf_set_tx_power(uint8_t power);
extern void lsip_reset(void);
#endif

/*
 * LOCAL FUNCTION DEFINITIONS
 ****************************************************************************************
 */

/// Reject a command whose payload is shorter than the structure it is cast to
#define BT_AT_CTRL_CHECK_LEN(cmd, type)                                     \
    do {                                                                    \
        if ((cmd)->data_len < sizeof(type)) {                               \
            CLOGD("at ctrl len err,id:0x%x,len:%d", (cmd)->at_id,           \
                  (cmd)->data_len);                                         \
            return BT_TASK_EVENT_HANDLED;                                   \
        }                                                                   \
    } while (0)

/**
 ****************************************************************************************
 * @brief Execute the AT commands that belong to the controller.
 *
 * @param[in] cmd  AT command carried by the BT_OS_AT_SEND_EVT message
 *
 * @return BT_TASK_EVENT_HANDLED when the identifier belongs to the controller,
 *         BT_TASK_EVENT_NOT_HANDLED otherwise so that the host can still process it.
 ****************************************************************************************
 */
static bt_task_event_result_t bt_at_ctrl_cmd_handle(const bt_at_cmd_t *cmd)
{
    switch (cmd->at_id) {
#if (BT_EMB_PRESENT || BLE_EMB_PRESENT)
    case BT_AT_RF_TEST_TONE_START_CMD:
        {
            const rf_test_tone_start_cmd_t *params;

            BT_AT_CTRL_CHECK_LEN(cmd, rf_test_tone_start_cmd_t);
            params = (const rf_test_tone_start_cmd_t *)cmd->data;
            CLOGD("at ctrl tone start,ch:%d,pwr:%d", params->channel, params->power);
            rf_start_test_tone(params->channel, params->power);
        }
        break;

    case BT_AT_RF_TEST_TONE_STOP_CMD:
        CLOGD("at ctrl tone stop");
        rf_stop_test_tone();
        break;

    case BT_AT_BT_SET_TX_POWER_CMD:
        {
            const rf_set_tx_power_cmd_t *params;

            BT_AT_CTRL_CHECK_LEN(cmd, rf_set_tx_power_cmd_t);
            params = (const rf_set_tx_power_cmd_t *)cmd->data;
            CLOGD("at ctrl tx power:%d", params->power);
            rf_set_tx_power(params->power);
        }
        break;

    case BT_AT_BT_RESET_CMD:
        CLOGD("at ctrl bt reset");
        lsip_reset();
        break;

#endif // (BT_EMB_PRESENT || BLE_EMB_PRESENT)

    default:
        /* not a controller command: let the host part of the chain look at it */
        return BT_TASK_EVENT_NOT_HANDLED;
    }

    return BT_TASK_EVENT_HANDLED;
}

/*
 * EXPORTED FUNCTION DEFINITIONS
 ****************************************************************************************
 */

bt_task_event_result_t bt_task_control_handle(const btos_event_t *event, uint8_t *msg_free)
{
    if (event == NULL || event->msg_body == NULL) {
        return BT_TASK_EVENT_NOT_HANDLED;
    }

    (void)msg_free;
    switch (event->msg_body->msg_id) {
    case BT_OS_AT_SEND_EVT:
        if (event->msg_body->param_len < sizeof(bt_at_cmd_t)) {
            return BT_TASK_EVENT_NOT_HANDLED;
        }
        return bt_at_ctrl_cmd_handle((const bt_at_cmd_t *)event->msg_body->param);

    default:
        return BT_TASK_EVENT_NOT_HANDLED;
    }
}
