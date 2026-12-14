/**
 ****************************************************************************************
 *
 * @file ipc_bt_ctrl.c
 *
 * @brief BT HCI IPC transport - AP side (BT Controller)
 *
 * AP core runs BT Controller.
 * - Receives HCI CMD/ACL TX from Host (CP) via H2C channel
 * - Sends HCI EVT/ACL RX to Host (CP) via C2H channel
 *
 * Modeled after ipc_wifi_mac.c
 *
 * Copyright (C) ListenAI 2025
 *
 ****************************************************************************************
 */

#include <string.h>
#include <stdbool.h>
#include "rtos_al.h"
#include "ls_rtos.h"
#include "log_print.h"
#include "platform.h"
#include "btos_al.h"
#include "bt_os_task.h"
#include "ipc_link.h"
#include "ipc_core.h"
#include "ipc_rx_task.h"
#include "ipc_bt_ctrl.h"

#include "bt_ipc_api.h"

extern struct ipc_shared_env_tag ipc_shared_env;
#include "bt_os_task.h"

//#ifdef CFG_AMP_IPC_BT_CHAN

/*
 * LOCAL VARIABLES
 ****************************************************************************************
 */


/** Local H2C channel - receives CMD/ACL from Host */
static struct ipc_ccb *bt_ctrl_local_ccb;
/** Remote C2H channel - sends EVT/ACL to Host */
static struct ipc_ccb *bt_ctrl_remote_ccb;

/** H2C receive task handle (for deinit) */
//static rtos_task_handle bt_c2h_task_handle;

/** Transport statistics */
static struct bt_ipc_stats bt_ctrl_stats;

static int32_t ipc_bt_ctrl_post_to_bt_task(const btos_event_t *event)
{
    if (!btos_send_event(OS_TASK_ID_BT, event, BTOS_TASK_NO_DELAY))
    {
        CLOGE("BT IPC: failed to post C2H packet to BT task");
        return -1;
    }

    return 0;
}

/*
 * C2H SEND FUNCTIONS (Controller -> Host)
 ****************************************************************************************
 */

/**
 * @brief Send a raw HCI packet from Controller to Host via C2H channel.
 *
 * Implements retry-on-ring-full logic inspired by Zephyr's bt_ipc_send():
 * when ipc_send returns IPC_ERR_NO_BUFF (ring full), retries up to
 * BT_IPC_SEND_RETRY_COUNT times with BT_IPC_SEND_RETRY_DELAY_MS between attempts.
 *
 * @return 0 on success, IPC error code on failure
 */

int32_t ipc_bt_ctrl_c2h_send(const uint8_t *data, uint16_t len)
{
    int32_t ret;
    int retries;
#if 0
    uint8_t m_ret;
    uint16_t send_len;
    btos_event_t event;

    m_ret = cp_btos_malloc_api((void**)&event.msg_body, sizeof(btos_msg_t) +  len);

    CLOGI("ipc_bt_ctrl_c2h_send, data:0x%x-%d, m_ret:%d, msg_body:0x%x", data, len, m_ret, event.msg_body);

    if(m_ret == 0)
    {
        event.msg_body->param_len = len;
        event.msg_body->msg_id = BT_OS_IPC_HCI_C2H_SEND_EVT;
        memcpy(event.msg_body->param, data, len);
        /* Only send actual used bytes for efficiency */
        send_len = sizeof(event.msg_body);
    }
    else
    {
        CLOGI("cp_btos_malloc_api failed");
        return - 1;
    }
#endif
    /* Retry loop on ring-full, inspired by Zephyr ipc_service_send retry */
    for (retries = 0; retries <= BT_IPC_SEND_RETRY_COUNT; retries++)
    {
        ret = ipc_send(bt_ctrl_remote_ccb, data, len, IPC_TIMEOUT);
        if (ret == IPC_ERR_OK)
        {
            //ke_msg_free((struct ke_msg const *)data);
            bt_ctrl_stats.tx_count++;
            return 0;
        }

        /* Only retry on buffer-full; other errors are terminal */
        if (ret != IPC_ERR_NO_BUFF && ret != IPC_ERR_NO_MEM)
            break;

        if (retries < BT_IPC_SEND_RETRY_COUNT)
        {
            bt_ctrl_stats.tx_retry_count++;
            rtos_task_suspend(BT_IPC_SEND_RETRY_DELAY_MS);
        }
    }

    bt_ctrl_stats.tx_err_count++;
    CLOGE("BT IPC: C2H send failed  len=%d ret=%d", len, ret);
    return ret;
}




/*
 * H2C RECEIVE TASK (Host -> Controller)
 ****************************************************************************************
 */

/**
 * @brief Task receiving H2C packets from Host.
 *
 * Blocks on ipc_get_rbuffer waiting for CMD/ACL/SCO/ISO packets
 * from the Host side, then dispatches via callback.
 */
static int32_t ipc_bt_ctrl_task_callback(struct ipc_ccb *ccb, struct ipc_msg_desc *desc, void *param)
{
    int32_t ret = IPC_MSG_RELEASE;
    btos_event_t event;
    uint8_t *msg = desc->data;

    //memcpy(&event.msg_body, msg, sizeof(event.msg_body));
    //event.msg_body = (btos_msg_t *)(*(btos_msg_t *)msg);

    if (msg)
    {
        event.msg_body = btos_malloc(sizeof(btos_msg_t) + sizeof(msg));
        event.msg_body->msg_id = BT_OS_IPC_HCI_H2C_SEND_EVT;
        event.msg_body->param_len = sizeof(msg);
        memcpy(event.msg_body->param, &msg, sizeof(msg));

        //CLOGI("ipc_bt_ctrl_task, msg:0x%x,event.msg_body:0x%x, msg_id:0x%x", msg, event.msg_body, event.msg_body->msg_id);

        if (ipc_bt_ctrl_post_to_bt_task(&event) == 0)
        {
            ret = IPC_MSG_HOLD;
            bt_ctrl_stats.rx_count++;
        }
        else
        {
            bt_ctrl_stats.rx_err_count++;
        }
    }

    return ret;
}

uint8_t ipc_bt_ctrl_free_buf(uint8_t *msg)
{
    //CLOGI("ipc_bt_ctrl_free_buf, msg:0x%x", msg);
    ipc_free_rbuffer(bt_ctrl_local_ccb, msg, 0);
    return 0;
}

/*
 * INITIALIZATION
 ****************************************************************************************
 */

/**
 * @brief Initialize BT HCI IPC channels on AP side.
 *
 * Creates:
 *   - H2C channel (local, USER_MODE): Controller reads CMD/ACL from Host
 *   - C2H channel (remote): Controller writes EVT/ACL to Host
 *   - H2C receive task
 *
 * @param shared   IPC shared memory environment
 * @param h2c_cb   Callback for H2C packet dispatch to Controller stack
 */
int32_t ipc_bt_ctrl_init(void)
{
    struct ipc_queue *h2c_q, *c2h_q;
    struct ipc_rx_task_env *ipc_rx_task_env;

    //bt_c2h_recv_cb = c2h_cb;
    memset(&bt_ctrl_stats, 0, sizeof(bt_ctrl_stats));

    /* H2C queue: the peer core receives on it, so it is remote to us. */
    h2c_q = ipc_get_queue(&ipc_shared_env.bt.h2c.ring);
    if (h2c_q == NULL)
        goto ERROR1;

    bt_ctrl_remote_ccb = ipc_chan_create(IPC_CHAN_BT, h2c_q,
                                         ipc_platform_event_notify, NULL, IPC_CHAN_FLAGS_REMOTE);
    if (bt_ctrl_remote_ccb == NULL)
        goto ERROR2;

    /* C2H queue: we receive on it, so it is local (user-mode). */
    c2h_q = ipc_get_queue(&ipc_shared_env.bt.c2h.ring);
    if (c2h_q == NULL)
        goto ERROR3;

    bt_ctrl_local_ccb = ipc_chan_create(IPC_CHAN_BT, c2h_q,
                                        ipc_platform_event_notify, NULL, IPC_CHAN_FLAGS_USER_MODE);
    if (bt_ctrl_local_ccb == NULL)
        goto ERROR4;

    /* Create H2C receive task */
    ipc_rx_task_env = rtos_malloc(sizeof(struct ipc_rx_task_env));
    if (ipc_rx_task_env != NULL)
    {
        int32_t res;

        ipc_rx_task_env->ccb = bt_ctrl_local_ccb;
        ipc_rx_task_env->callback = ipc_bt_ctrl_task_callback;
        ipc_rx_task_env->param = NULL;

#ifdef TASK_CREATE_STATIC
    static rtos_stack_type bt_h2c_task_stack[BT_IPC_TASK_STACK_SIZE];
    static rtos_static_task_tcb bt_h2c_task_tcb;
    res = rtos_task_create_static(ipc_rx_task, "bt_ctrl", IPC_BT_CTRL_TASK, BT_IPC_TASK_STACK_SIZE, ipc_rx_task_env,
                                    BT_IPC_TASK_PRIORITY, NULL, bt_h2c_task_stack, &bt_h2c_task_tcb);
#else
    res = rtos_task_create(ipc_rx_task, "bt_ctrl", IPC_BT_CTRL_TASK, BT_IPC_TASK_STACK_SIZE, ipc_rx_task_env, BT_IPC_TASK_PRIORITY, NULL);
#endif

        if (!res)
        {
            CLOGD("BT IPC: BT ctrl channels initialized");
            return 0;
        }
    }

    rtos_free(bt_ctrl_local_ccb);
ERROR4:
    rtos_free(c2h_q);
ERROR3:
    rtos_free(bt_ctrl_remote_ccb);
ERROR2:
    rtos_free(h2c_q);
ERROR1:
    CLOGE("BT IPC: Failed to init bt ctrl channels");
    return -1;
}

/**
 * @brief Get transport statistics for AP side.
 */
const struct bt_ipc_stats *ipc_bt_ctrl_get_stats(void)
{
    return &bt_ctrl_stats;
}
