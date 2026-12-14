/**
 ****************************************************************************************
 *
 * @file ipc_link.c
 *
 * @brief The IPC link between the two cores.
 *
 * One implementation for both cores. The two ends differ only in which
 * features a build enables, never in a master/slave role:
 *
 *   - Which queue is local and which is remote comes from BOOT_HARTID
 *     (IPC_LOCAL_HARTID / IPC_PEER_HARTID).
 *   - Who publishes the config area is whoever initialized the shared region
 *     with ipc_mem_init().
 *   - The console split is CFG_AMP_IPC_PRINT_READER / CFG_AMP_IPC_PRINT_WRITER.
 *
 * Copyright (C) ListenAI 2023
 *
 ****************************************************************************************
 */

#include <string.h>
#include <stdbool.h>
#include "rtos_al.h"
#include "ls_rtos.h"
#include "platform.h"
#include "ipc_link.h"
#include "ipc_mem.h"
#include "ipc_msg.h"
#include "ipc_rx_task.h"
#include "ipc_mrpc_service.h"
#include "ls_event.h"
#include "mrpc.h"
#include "ic_spinlock.h"
#ifdef CFG_AMP_IPC_BUS
#include "ipc_bus.h"
#endif
#ifdef CFG_AMP_IPC_MRPC_SERVER_OTP
#include "mrpc_otp_api_server.h"
#endif
#ifdef CFG_IPC_TEST_CASE
#include "ipc_test.h"
#endif
#include "vrtc.h"

struct ipc_shared_env_tag ipc_shared_env __SHAREDRAM_AMP_IPC_ENV;


struct ipc_link_env_tag
{
    struct ipc_shared_env_tag *shared;
    uint32_t *config;
    bool      up;
    /* The four channels every link has, whatever runs on top. */
    struct ipc_ccb *chan_msg_local;
    struct ipc_ccb *chan_msg_remote;
    struct ipc_ccb *chan_sig_local;
    struct ipc_ccb *chan_sig_remote;
};

static struct ipc_link_env_tag ipc_link_env;

#ifdef CFG_AMP_IPC_PRINT_READER
extern void rtos_ipc_dbg_task_resume(int32_t isr);
extern void ipc_dbg_init(volatile struct ipc_dbg_tag *buffer);
#endif

int32_t ipc_link_send_msg(struct ipc_ep *ep, void *data, uint32_t len, void *resp)
{
    int32_t ret = 0;

    if (ipc_msg_send(ep, data, len, resp, IPC_MSG_TIMEOUT_MS) != IPC_ERR_OK)
        ret = -1;

    return ret;
}

struct ipc_ep* ipc_link_ep_register(uint32_t ep_idx, ipc_ep_handler_t handler, void *arg)
{
    return ipc_ep_register(IPC_CHAN_MSG, IPC_CHAN_MSG, ep_idx, IPC_EP_ANY, handler, arg);
}

int32_t ipc_link_msg_push(uint32_t chan, uint32_t ep_idx, int32_t len, void *data)
{
    int32_t ret = 0;
    struct ipc_msg_desc desc;
    struct ipc_ccb *ccb;

    ccb = ipc_get_ccb(chan, CHAN_REMOTE);
    if (ccb)
    {
        desc.hdr.dst_id   = ipc_get_peer_eid(chan, ep_idx);
        desc.hdr.src_id   = ipc_get_eid(IPC_CHAN_MSG, IPC_EP_IND);
        desc.hdr.flags    = 0;
        desc.hdr.seq      = 0;
        desc.hdr.data_len = len;
        desc.data = data;

        if (ipc_sendto(ccb, &desc, IPC_TIMEOUT) != IPC_ERR_OK)
            ret = -1;
    }

    return ret;
}

static volatile bool ipc_peer_services_ready;

static int32_t ipc_link_signal_handler(void *ccb, void *signal)
{
    uint32_t sig_code;

    ic_spin_lock(IC_SPIN_LOCK_TYPE_IPC);
    sig_code = *((uint32_t*)signal);
    *((uint32_t*)signal) = 0;
    ic_spin_unlock(IC_SPIN_LOCK_TYPE_IPC);

    if (sig_code & IPC_SIG_SERVICES_READY)
        ipc_peer_services_ready = true;

    if (sig_code & IPC_SIG_LINKUP)
    {
        ipc_link_env.up = true;
        CLOGD("IPC link up");
    }

#ifdef CFG_AMP_IPC_HALT_BY_PEER_CORE
    if (sig_code & IPC_SIG_HALT)
    {
        ipc_halt_by_peer(true);
    }
#endif

#ifdef CFG_AMP_IPC_PRINT_READER
    if (sig_code & IPC_SIG_PRINT)
    {
        rtos_ipc_dbg_task_resume(1);
    }
#endif

#if CONFIG_PM
#if defined(CFG_VRTC_PROXY) && CFG_VRTC_PROXY
    if (sig_code & IPC_SIG_VRTC_ALERT)
    {
        vrtc_handle_ipc_alert(0);
    }
#endif

#if defined(CFG_VRTC) && CFG_VRTC
    if (sig_code & IPC_SIG_VRTC_SET)
    {
        vrtc_handle_ipc_req();
    }
#endif

    if (sig_code & IPC_SIG_ENTER_IDLE)
    {
        ;
    }
#endif

    return 0;
}

bool ipc_link_is_up(void)
{
    if ((ipc_link_env.up == false) && (ipc_get_signal_state() & IPC_SIG_LINKUP))
    {
        ipc_link_env.up = true;
    }
    return ipc_link_env.up;
}

bool ipc_link_wait_services_ready(uint32_t timeout_ms)
{
    uint32_t started = rtos_get_time();
    while (!ipc_peer_services_ready)
    {
        if (ipc_get_signal_state() & IPC_SIG_SERVICES_READY)
            return true;
        if ((int32_t)timeout_ms >= 0 &&
            (uint32_t)(rtos_get_time() - started) >= timeout_ms)
            return false;
        rtos_delay(1);
    }
    return true;
}

bool ipc_link_wait_up(uint32_t timeout_ms)
{
    uint32_t i = 0;

    while (!ipc_link_is_up() && i++ < timeout_ms)
        rtos_delay(1);

    return ipc_link_is_up();
}

#ifdef CFG_AMP_IPC_PRINT_WRITER
int32_t ipc_link_printf(char *string, int32_t len)
{
    uint16_t size = 0;
    int32_t ret = -1;
    struct ipc_msg_hdr *msg;

    if ((string == NULL) || (len <= 0))
        return -1;

    msg = (struct ipc_msg_hdr*)ipc_get_tbuffer(ipc_link_env.chan_msg_remote, &size, IPC_TIMEOUT);
    if (msg)
    {
        char *dst = (char *)msg->data;
        uint32_t copy_len;
        struct ipc_msg_desc desc;

        size -= sizeof(struct ipc_msg_hdr);
        msg->id  = IPC_IND_PRINT;
        msg->len = (len + 1) >= size ? size : (len + 1);
        copy_len = msg->len - 1;

        memcpy(dst, string, copy_len);
        if ((len + 1) > size)
        {
            dst[size - 3] = '*';
            dst[size - 2] = '\n';
            dst[size - 1] = '\0';
        }
        else
        {
            dst[copy_len] = '\0';
        }

        desc.hdr.dst_id = ipc_get_peer_eid(IPC_CHAN_MSG, IPC_EP_IND);
        desc.hdr.src_id = ipc_get_eid(IPC_CHAN_MSG, IPC_EP_IND);
        desc.hdr.flags = 0;
        desc.hdr.seq = 0;
        desc.hdr.data_len = sizeof(struct ipc_msg_hdr) + msg->len;
        desc.data = msg;

        ipc_send_tbuffer(ipc_link_env.chan_msg_remote, &desc);
        ret = 0;
    }

    return ret;
}

void ipc_link_putchar(char c)
{
    char string[2];

    string[0] = c;
    string[1] = 0;

    ipc_link_printf(string, 1);
}
#endif /* CFG_AMP_IPC_PRINT_WRITER */

static int32_t ipc_link_init_msg_chan(ipc_rx_task_callback_t cb)
{
    struct ipc_queue *local_msg_q, *remote_msg_q;
    struct ipc_rx_task_env *ipc_rx_task_env;

    local_msg_q = ipc_get_queue(ipc_shared_rx_queue(IPC_LOCAL_HARTID));
    if (local_msg_q == NULL)
        goto ERROR1;

    ipc_link_env.chan_msg_local = ipc_chan_create(IPC_CHAN_MSG, local_msg_q,
                                                  ipc_platform_event_notify, NULL, IPC_CHAN_FLAGS_USER_MODE);
    if (ipc_link_env.chan_msg_local == NULL)
        goto ERROR2;

    remote_msg_q = ipc_get_queue(ipc_shared_rx_queue(IPC_PEER_HARTID));
    if (remote_msg_q == NULL)
        goto ERROR3;

    ipc_link_env.chan_msg_remote = ipc_chan_create(IPC_CHAN_MSG, remote_msg_q,
                                                   NULL, NULL, IPC_CHAN_FLAGS_REMOTE);
    if (ipc_link_env.chan_msg_remote == NULL)
        goto ERROR4;

    ipc_msg_mgmt_init((void*)ipc_link_env.chan_msg_remote, IPC_MSG_POOL_SIZE);

    ipc_rx_task_env = rtos_malloc(sizeof(struct ipc_rx_task_env));
    if (ipc_rx_task_env != NULL)
    {
        int32_t res;

        ipc_rx_task_env->ccb = ipc_link_env.chan_msg_local;
        ipc_rx_task_env->callback = cb;
        ipc_rx_task_env->param = NULL;
#ifdef TASK_CREATE_STATIC
        static rtos_stack_type ipc_msg_task_stack_buf[LS_IPC_MSG_TASK_STACK_SIZE];
        static rtos_static_task_tcb ipc_msg_task_control;
        res = rtos_task_create_static(ipc_rx_task, "ipc_msg", IPC_MSG_TASK, LS_IPC_MSG_TASK_STACK_SIZE,
                    ipc_rx_task_env, LS_IPC_MSG_TASK_PRIORITY, NULL,
                    ipc_msg_task_stack_buf, &ipc_msg_task_control);
#else
        res = rtos_task_create(ipc_rx_task, "ipc_msg", IPC_MSG_TASK, LS_IPC_MSG_TASK_STACK_SIZE,
                    ipc_rx_task_env, LS_IPC_MSG_TASK_PRIORITY, NULL);
#endif
        if (!res)
            return 0;
    }

    rtos_free(ipc_link_env.chan_msg_remote);
ERROR4:
    rtos_free(remote_msg_q);
ERROR3:
    rtos_free(ipc_link_env.chan_msg_local);
ERROR2:
    rtos_free(local_msg_q);
ERROR1:
    CLOGE("Failed to init msg chan");
    return -1;
}

static int32_t ipc_link_init_signal_chan(ipc_chan_callback_t cb)
{
    ipc_link_env.chan_sig_local = ipc_chan_create(IPC_CHAN_SIGNAL, NULL, cb,
                                                  (void*)&ipc_shared_env.hart_signal[IPC_LOCAL_HARTID].state,
                                                  IPC_CHAN_FLAGS_SIGNAL);
    if (ipc_link_env.chan_sig_local == NULL)
        goto ERROR1;

    ipc_link_env.chan_sig_remote = ipc_chan_create(IPC_CHAN_SIGNAL, NULL, NULL, NULL,
                                                   (IPC_CHAN_FLAGS_SIGNAL | IPC_CHAN_FLAGS_REMOTE));
    if (ipc_link_env.chan_sig_remote == NULL)
        goto ERROR2;

    return 0;

ERROR2:
    rtos_free(ipc_link_env.chan_sig_local);
ERROR1:
    CLOGE("Failed to init signal chan");
    return -1;
}

static void ipc_link_publish_config(void)
{
    struct ipc_config_item *item;

    item      = (struct ipc_config_item*)ipc_link_env.config;
    item->id  = IPC_CFG_END;
    item->len = 0;

    ipc_link_env.shared->state = IPC_READY;
}

int32_t ipc_link_init(void)
{
    int32_t res;
    struct mrpc_server_env *mrpc_server = NULL;

    ipc_link_env.config = (uint32_t*)ipc_shared_env.config;
    ipc_link_env.shared = &ipc_shared_env;
    ipc_link_env.up     = false;
    ipc_peer_services_ready = false;

    /* Both cores must agree on the shared layout before anything uses it. */
    if (ipc_shared_layout_check() != 0)
    {
        CLOGE("IPC shared layout mismatch.");
        return -1;
    }

    amp_shared_bind(&ipc_shared_env.amp_shared);
    ipc_init(&ipc_shared_env.hart_signal[IPC_LOCAL_HARTID], &ipc_shared_env.hart_signal[IPC_PEER_HARTID]);
    res  = ipc_link_init_signal_chan(ipc_link_signal_handler);
    res |= ipc_link_init_msg_chan(ipc_recv_msg_callback);

#ifdef CFG_AMP_IPC_INDICATION
    ipc_link_ep_register(IPC_EP_IND, ipc_indication_handler, NULL);
#endif

#ifdef CFG_AMP_IPC_MRPC_SERVER
    mrpc_server = mrpc_server_init(IPC_CHAN_MSG, IPC_EP_MRPC_SRV);
    res |= ipc_mrpc_register_services(mrpc_server);
#ifdef CFG_AMP_IPC_BUS
    res |= ipc_mrpc_register_bus_service(
        mrpc_server_init(IPC_CHAN_MSG, IPC_EP_MRPC_BUS_SRV));
#endif
#endif
#ifdef CFG_AMP_IPC_MRPC_CLIENT
    mrpc_client_init(IPC_CHAN_MSG, IPC_CHAN_MSG, IPC_EP_MRPC_CLT, IPC_EP_MRPC_SRV);
#ifdef CFG_AMP_IPC_BUS
    res |= ipc_mrpc_init_bus_client();
#endif
#endif

#if defined(CFG_AMP_IPC_HALT_PEER_CORE) || defined(CFG_AMP_IPC_HALT_BY_PEER_CORE)
    ipc_halt_peer_init();
#endif
#ifdef CFG_AMP_IPC_PRINT_READER
    ipc_dbg_init(&ipc_shared_env.dbg_buffer);
#endif
#ifdef CFG_IPC_TEST_CASE
    ipc_test_case_init(mrpc_server);
#endif
    if (ipc_mem_is_owner())
        ipc_link_publish_config();

    ipc_irq_enable();
    if (res == 0)
        ipc_send_signal(IPC_SIG_SERVICES_READY);

    return res;
}
