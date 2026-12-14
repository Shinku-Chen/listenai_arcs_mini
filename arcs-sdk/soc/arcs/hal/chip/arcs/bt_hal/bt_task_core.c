/*
 * bt_task_core.c
 *
 *  bt stack interface functions
 */

/*
 * INCLUDES
 ****************************************************************************************
 */
#include <string.h>
#include <assert.h>
#include <stdlib.h>    // standard lib functions
#include <stddef.h>    // standard definitions
#include <stdint.h>    // standard integer definition
#include <stdbool.h>   // boolean definition

#include "log_print.h"
//#include "plf.h"

#include "ble_task.h"
#include "ble_drv.h"
#include "ble_plf_config.h"
#include "ble_gap.h"
#include "ble_prf.h"

#include "bt_service.h"
#include "bt_storage_port.h"
#include "bt_hci_ipc_transport.h"
#include "bt_task_dispatch.h"
#include "btos_al.h"

#include "bt_platform.h"

#if !BT_CFG_LOCAL_HOST
#include "bt_os_task.h"
#endif

#include "bt_stack_cfg.h"
#include "aud_common.h"

#if BT_CFG_LOCAL_HOST
#include "atcmd_bt_if.h"
#include "bt_app_if.h" /* target-specific BT_AT_CMD_PRESENT */
#endif

/*
 * LOCAL FUNCTIONS DECLARATION
 ****************************************************************************************
 */
extern void lsip_isr_notify_reg(void *notify);

/* The BT OS callback table and notify queue belong to the core task. */
extern void bt_stack_if_init(uint8_t type);
extern uint8_t bt_stack_if_msg_handle(btos_event_t *msg);
extern uint8_t bt_stack_if_user_schedule(void);

#define BT_CLOSE_DISCONNECT_TIMEOUT_MS    (3000U)
static TimerHandle_t s_bt_close_timer;

static btos_msg_t s_notify_msg = {
    .msg_id = BT_OS_NOTIFY_EVT,
    .param_len = 0,
};

static void bt_close_timer_cb(TimerHandle_t timer);
uint8_t bt_send_schedule_notify(void);

static void bt_close_timer_stop(void)
{
    TimerHandle_t timer = s_bt_close_timer;

    s_bt_close_timer = NULL;

    if (timer != NULL) {
        btos_timer_cancel(timer);
    }
}

static bool bt_close_timer_start(void)
{
    /* Keep one timeout for the whole close-disconnect sequence. */
    if (s_bt_close_timer != NULL) {
        return true;
    }

    s_bt_close_timer = btos_timer_creat(TIMER_TYPE_SINGLE,
                                        BT_CLOSE_DISCONNECT_TIMEOUT_MS,
                                        bt_close_timer_cb);
    if (s_bt_close_timer == NULL) {
        CLOGE("BT close timer create failed");
        return false;
    }

    return true;
}

static void bt_close_timer_cb(TimerHandle_t timer)
{
    bt_stack_if_env_tag_t *stack_env = bt_stack_if_get_env();

    if ((timer == NULL) || (timer != s_bt_close_timer) ||
        (stack_env->bt_open != BT_STATE_CLOSING_WAIT_DIS)) {
        return;
    }

    CLOGW("BT close disconnect timeout,forcing close");
    stack_env->bt_open = BT_STATE_CLOSING_WAIT_CTRL;
#if BT_CFG_LOCAL_HOST
    stack_env->bt_close_status = BT_GAP_ERR_TIMEOUT;
#endif
    bt_send_schedule_notify();
}

static const os_task_cb_t s_bt_stack_os_cb = {
    .cb_os_init          = bt_stack_if_init,
    .cb_os_msg_handle    = bt_stack_if_msg_handle,
    .cb_os_user_schedule = bt_stack_if_user_schedule,
};

uint8_t bt_send_schedule_notify_isr(void)
{
    bt_stack_if_env_tag_t *stack_env = bt_stack_if_get_env();

    if (stack_env->bt_notify_pending_num < BT_NOTIFY_PENDING_MAX) {
        btos_event_t event;

        stack_env->bt_notify_pending_num++;
        event.msg_body = &s_notify_msg;
        btos_send_event_isr(OS_TASK_ID_BT, &event);
    } else {
        static uint16_t full_count;

        if (++full_count >= 200) {
            full_count = 0;
        }
    }

    return 0;
}

uint8_t bt_send_schedule_notify(void)
{
    bt_stack_if_env_tag_t *stack_env = bt_stack_if_get_env();

    if (stack_env->bt_notify_pending_num < BT_NOTIFY_PENDING_MAX) {
        btos_event_t event;

        stack_env->bt_notify_pending_num++;
        event.msg_body = &s_notify_msg;
        return btos_send_event(OS_TASK_ID_BT, &event,
                               (uint32_t)BTOS_TASK_MAX_DELAY);
    }

    static uint16_t full_count;

    if (++full_count >= 200) {
        CLOGD("bt notify queue full:%d", stack_env->bt_notify_pending_num);
        full_count = 0;
    }
    return 0;
}

void bt_rcv_schedule_notify(void)
{
    bt_stack_if_env_tag_t *stack_env = bt_stack_if_get_env();

    if (stack_env->bt_notify_pending_num > 0) {
        stack_env->bt_notify_pending_num--;
    }
}

os_task_cb_t *bt_stack_if_get_cb(void)
{
    return (os_task_cb_t *)&s_bt_stack_os_cb;
}

static void bt_stack_init(uint8_t init_state);
static uint8_t bt_stack_can_sleep();
static void bt_stack_sleep(uint16_t sleep_state);
static void bt_stack_user_schdule();

extern struct plf_sys_config bt_stack_plf_cfg;
extern ble_gap_cfg_t bt_stack_dev_cfg;

#if BT_CFG_LOCAL_HOST
extern void app_bt_close_cmp_ind(uint8_t type, uint8_t status);
static const ble_task_cb_t bt_stack_cb = {
    .cb_ble_init        = bt_stack_init,
    #ifndef MFG_RAM_TEST
    .cb_ble_reset_cmp   = bt_stack_reset_cmp,
    #endif
    .cb_ble_can_sleep   = bt_stack_can_sleep,
    .cb_ble_sleep       = bt_stack_sleep,
    .cb_user_schedule   = bt_stack_user_schdule,
};
#endif

/*
 * GLOBAL VARIABLES
 ****************************************************************************************
 */

extern struct ble_rf_api lsip_rf;
bt_stack_if_env_tag_t bt_stack_env;

#if BT_CFG_LOCAL_HOST
void bt_stack_if_close_error(uint8_t conidx, uint8_t result)
{
    bt_stack_if_env_tag_t *stack_env = bt_stack_if_get_env();
#if BT_STACK_PRESENT
    if (result &&
        (stack_env->bt_open == BT_STATE_CLOSING_WAIT_DIS) &&
        (stack_env->bt_ble_connected == 0) &&
        stack_env->bt_classic_connected &&
        (conidx == stack_env->bt_classic_conidx)) {
        CLOGW("BT_CLOSE disconnect completion rejected,c:%u,status:0x%02x",
              conidx, result);
        stack_env->bt_classic_connected = 0;
        stack_env->bt_classic_a2dp_connected = 0;
        stack_env->bt_classic_avrcp_connected = 0;
        stack_env->bt_classic_hfp_connected = 0;
        stack_env->bt_open = BT_STATE_CLOSING_WAIT_CTRL;
        stack_env->bt_close_status = result;
    }
#endif
}
#endif

/*
 * LOCAL FUNCTIONS
 ****************************************************************************************
 */

/**
 ****************************************************************************************
 * @brief initialize platform
 *
 *
 ****************************************************************************************
 */

static void bt_stack_init(uint8_t init_state)
{
    CLOGD("bt_stack_init,state:%d", init_state);

    if(init_state == BLE_TASK_INIT)
    {
        ble_task_reset();
    }
#if (BT_EMB_PRESENT || BLE_EMB_PRESENT)
    if (init_state == BLE_TASK_RST || init_state == BLE_TASK_INIT)
    {
        // Reset the RF
        lsip_rf.reset();
    }
#else
    {
        extern void lsip_nvds_init(struct lsip_nvds_api *lsip_nvs_param);
        struct lsip_nvds_api lsip_nvs_env = {
            .get = bt_stack_nvs_get,
            .set = bt_stack_nvs_set,
            .del = bt_stack_nvs_del
            };
        lsip_nvds_init(&lsip_nvs_env);
    }

#endif //(BT_EMB_PRESENT || BLE_EMB_PRESENT)

#if (AUDIO_SYNC_SUPPORT)
    audio_sync_init();
#endif //(AUDIO_SYNC_SUPPORT)

}

static uint8_t bt_stack_can_sleep()
{
    return 0;
}

static void bt_stack_sleep(uint16_t sleep_state)
{
// TODO:
}

static void bt_stack_user_schdule()
{
    //app_schedule();
}

bt_stack_if_env_tag_t *bt_stack_if_get_env(void)
{
    return &bt_stack_env;
}
extern void bt_platform_init(uint32_t flag);

void bt_stack_if_init(uint8_t type)
{
    CLOGD("bt if init:%d", type);
    bt_stack_if_env_tag_t *stack_env = bt_stack_if_get_env();

    bt_platform_init(0);

    memset(stack_env, 0x00, sizeof(bt_stack_if_env_tag_t));

    plf_set_config(&bt_stack_plf_cfg);
#if BT_CFG_LOCAL_HOST
    ble_task_pre_init(&bt_stack_cb);
#endif
#if (BLE_EMB_PRESENT || BT_EMB_PRESENT)
    lsip_isr_notify_reg(bt_send_schedule_notify_isr);
#endif
    stack_env->bt_open = BT_STATE_OPENING_WAITE_CTRL;
    ble_task_init();
    bt_send_schedule_notify();
}

void bt_stack_if_power_off(void)
{
    bt_stack_if_env_tag_t *stack_env = bt_stack_if_get_env();

    CLOGD("bt_stack_if_power_off");

    bt_close_timer_stop();
    bt_platform_close(0);
    stack_env->bt_open = BT_STATE_CLOSED;
    stack_env->bt_ble_connected = 0;
#if BT_STACK_PRESENT
    stack_env->bt_classic_connected = 0;
    stack_env->bt_classic_a2dp_connected = 0;
    stack_env->bt_classic_avrcp_connected = 0;
    stack_env->bt_classic_hfp_connected = 0;
#endif
    stack_env->bt_notify_pending_num = 0;
#if BT_CFG_LOCAL_HOST
    app_bt_close_cmp_ind(stack_env->bt_close_type, stack_env->bt_close_status);
#endif
}

uint8_t bt_stack_if_close(uint8_t type)
{
    CLOGD("bt_stack_if_close:%d", type);
    uint8_t status = 0;
    bt_stack_if_env_tag_t *stack_env = bt_stack_if_get_env();
    if(stack_env->bt_open == BT_STATE_OPENED)
    {
#if BT_CFG_LOCAL_HOST
        stack_env->bt_close_type = type;
        stack_env->bt_close_status = 0;
#endif
        if(stack_env->bt_ble_connected == 0
#if BT_STACK_PRESENT
            && stack_env->bt_classic_connected == 0
#endif
            )
        {
            stack_env->bt_open = BT_STATE_CLOSING_WAIT_CTRL;
        }
        else///disconnet peer
        {
            stack_env->bt_open = BT_STATE_CLOSING_WAIT_DIS;
            bt_stack_if_close_discon(type);
        }
    }
    return status;
}
uint8_t bt_stack_if_close_discon(uint8_t type)
{
    CLOGD("bt_stack_if_close_discon:%d", type);
    uint8_t status = 0;
    bt_stack_if_env_tag_t *stack_env = bt_stack_if_get_env();
    if(stack_env->bt_open == BT_STATE_CLOSING_WAIT_DIS)
    {
        if(stack_env->bt_ble_connected == 0
#if BT_STACK_PRESENT
            && stack_env->bt_classic_connected == 0
#endif
            )
        {
            stack_env->bt_open = BT_STATE_CLOSING_WAIT_CTRL;
        }
        else///disconnet peer
        {
            /* Do not overwrite WAIT_CTRL if the close timer has expired. */
            if(stack_env->bt_ble_connected == 1)
            {
                ble_gap_disconnect(stack_env->bt_ble_conidx, BT_ERROR_REMOTE_DEV_POWER_OFF);
            }
#if BT_STACK_PRESENT
            else if(stack_env->bt_classic_connected == 1)
            {
                ble_gap_disconnect(stack_env->bt_classic_conidx, BT_ERROR_REMOTE_DEV_POWER_OFF);
            }
#endif

            if (!bt_close_timer_start()) {
#if BT_CFG_LOCAL_HOST
                stack_env->bt_close_status = BT_GAP_ERR_TIMEOUT;
#endif
                stack_env->bt_open = BT_STATE_CLOSING_WAIT_CTRL;
            }
        }
    }

    return status;
}

uint8_t bt_stack_if_open(uint8_t type)
{
    uint8_t status = 0;
    bt_stack_if_env_tag_t *stack_env = bt_stack_if_get_env();

    CLOGD("bt_stack_if_open,sta:%d",stack_env->bt_open);

    if(stack_env->bt_open == BT_STATE_CLOSED)
    {

        bt_platform_open(0);
        bt_stack_if_init(type);
    }
    else
    {
        status = stack_env->bt_open;
    }
    return status;
}

uint8_t bt_stack_if_check_msg_handle(btos_event_t* msg)
{
    btos_event_t *event = msg;
    if(event->msg_body)
    {
        if(((event->msg_body->msg_id >= BT_OS_SCAN_START_EVT) &&
            (event->msg_body->msg_id <= BT_OS_AUD_HFP_SEND_DATA_EVT)) ||
           ((event->msg_body->msg_id >= BT_OS_HFP_DISCONNECT_EVT) &&
            (event->msg_body->msg_id <= BT_OS_HFP_SEND_RAW_DATA_EVT)))
        {
            return 1;
        }
    }
    return 0;
}

static bt_task_event_result_t bt_task_public_handle(const btos_event_t *event,
                                                    uint8_t *msg_free)
{
    bt_task_event_result_t result = BT_TASK_EVENT_HANDLED;
    if (event == NULL || event->msg_body == NULL) {
        return BT_TASK_EVENT_NOT_HANDLED;
    }

    switch (event->msg_body->msg_id) {
#if BT_CFG_LOCAL_HOST
#if BT_AT_CMD_PRESENT
    case BT_OS_AT_SEND_EVT:
        bt_at_cmd_msg_handle((bt_at_cmd_t *)event->msg_body->param);
        break;
#endif
    case BT_OS_OPEN_EVT:
        bt_stack_if_open(0);
        break;
    case BT_OS_CLOSE_EVT:
        bt_stack_if_close(0);
        break;
    case BT_OS_INIT_EVT:
        bt_stack_if_init(0);
        break;
#endif
    case BT_OS_NOTIFY_EVT:
        bt_rcv_schedule_notify();
        *msg_free = 0;
        break;
    default:
        result = BT_TASK_EVENT_NOT_HANDLED;
        break;
    }
    return result;
}


uint8_t bt_stack_if_msg_handle(btos_event_t *msg)
{
    uint8_t msg_free = 1;
#if BT_CFG_LOCAL_HOST
    bt_stack_if_env_tag_t *stack_env = bt_stack_if_get_env();
#endif

    do {
        if (msg == NULL || msg->msg_body == NULL) {
            CLOGD("bt if body err");
            break;
        }

#if BT_CFG_LOCAL_HOST
        /* Accepted media buffers must reach the task handler during close so
         * their callbacks return ownership and release reserved TX credits. */
        if ((stack_env->bt_open != BT_STATE_OPENED) && bt_stack_if_check_msg_handle(msg) &&
            msg->msg_body->msg_id != BT_OS_A2DP_SEND_MEDIA_EVT &&
            msg->msg_body->msg_id != BT_OS_HFP_SEND_AUD_EVT) {
            CLOGD("Please open bt,state:%d ", stack_env->bt_open);
            break;
        }
#endif

#if BT_CFG_IPC_ENABLED && BT_CFG_IPC_BT_CHAN
        if (bt_hci_ipc_transport_handle(msg)) {
            break;
        }
#endif

#if BT_CFG_LOCAL_CONTROLLER
        if (bt_task_control_handle(msg, &msg_free)) {
            break;
        }
#endif
        if (bt_task_public_handle(msg, &msg_free)) {
            break;
        }
#if BT_CFG_LOCAL_HOST && BLE_HOST_PRESENT && !defined(WCN_TYPE_BT_SINGLE) && !defined(MFG_RAM_TEST)
        if (bt_task_ble_handle(msg, &msg_free)) {
            break;
        }
#endif
#if BT_CFG_LOCAL_HOST && BT_STACK_PRESENT
        if (bt_task_classic_handle(msg, &msg_free)) {
            break;
        }
#endif
#if BT_CFG_LOCAL_HOST && LEA_PRESENT
        if (bt_task_le_audio_handle(msg, &msg_free)) {
            break;
        }
#endif

        CLOGD("bt if msg err,id:%d", msg->msg_body->msg_id);
    } while (0);

#if BT_CFG_LOCAL_HOST
    if ((stack_env->bt_open != BT_STATE_CLOSED) &&
        (stack_env->bt_open != BT_STATE_CLOSING_WAIT_CTRL))
#endif
    {
        ble_task_execute();
    }
#if BT_CFG_LOCAL_HOST
    if (stack_env->bt_open == BT_STATE_CLOSING_WAIT_CTRL) {
        bt_stack_if_power_off();
    }
#endif
    return msg_free;
}

uint8_t bt_stack_if_user_schedule(void)
{
    /// if need
    return 1;
}
