/**
 ****************************************************************************************
 *
 * Copyright (C) ListenAI 2023
 *
 ****************************************************************************************
*/

#include <stdio.h>
#include <string.h>
#include <stdbool.h>
#include <rtos_al.h>
#include <ipc_shared.h>
#include <ipc_core.h>
#include <ipc_msg.h>





static struct ipc_msg_mgmt msg_mgmt_env;
static uint32_t ipc_msg_next_seq = 1;

#define container_of(ptr, type, member) \
    ((type *)((char *)(ptr) - offsetof(type, member)))



#define IPC_STRING(str) #str


const char * ipc_eid_str[] =
{
    IPC_STRING(EP_IND),
    IPC_STRING(EP_MRPC_SRV),
    IPC_STRING(EP_MRPC_CLT),
    IPC_STRING(EP_MRPC_SRV_TEST),
    IPC_STRING(EP_MRPC_CLT_TEST),
    IPC_STRING(EP_MRPC_CMN_SRV),
    IPC_STRING(EP_MRPC_CMN_CLT),
    IPC_STRING(EP_MRPC_BUS_CLT),
    IPC_STRING(EP_MRPC_BUS_SRV),
};
_Static_assert(sizeof(ipc_eid_str) / sizeof(ipc_eid_str[0]) == IPC_EP_MAX,
               "ipc_eid_str is out of step with the IPC_EP_* enum");

const char * ipc_chan_str[] =
{
    [IPC_CHAN_MSG]     = IPC_STRING(CHAN_MSG),
    [IPC_CHAN_SIGNAL]  = IPC_STRING(CHAN_SIGNAL),
    [IPC_CHAN_WIFI_TX] = IPC_STRING(CHAN_WIFI_TX),
    [IPC_CHAN_WIFI_RX] = IPC_STRING(CHAN_WIFI_RX),
    [IPC_CHAN_BT]      = IPC_STRING(CHAN_BT),
};
_Static_assert(sizeof(ipc_chan_str) / sizeof(ipc_chan_str[0]) == IPC_CHAN_MAX,
               "ipc_chan_str is out of step with the IPC_CHAN_* enum");

/*
 * Render an eid as "CHAN_MSG/EP_MRPC_SRV@c1" into buf, and return buf.
 *
 * Returning the buffer is the point: it lets an eid be passed as a plain %s
 * argument, so a whole log line is one logDbg() call. The trace this replaces
 * built each line from five to nine calls, which interleaves with whatever
 * other tasks are printing - that, more than the hex, is what made it
 * unreadable.
 *
 * IPC_INVALID_MSG_ID renders as "-", so "no source" needs no special case at
 * the call site.
 */
const char *ipc_eid_fmt(union ipc_eid eid, char *buf, uint32_t len)
{
    uint8_t ep;

    if (eid.val == IPC_INVALID_MSG_ID)
    {
        snprintf(buf, len, "-");
        return buf;
    }

    ep = IPC_EID_EP(eid);
    snprintf(buf, len, "%s/%s@c%u",
             (eid.id.chan < IPC_CHAN_MAX) ? ipc_chan_str[eid.id.chan] : "CHAN?",
             (ep < IPC_EP_MAX) ? ipc_eid_str[ep] : "EP?",
             IPC_EID_CORE(eid));

    return buf;
}

/*
 * Render message-block flags as "REQ_CFM|WAIT_CFM" into buf, and return buf.
 *
 * Which flags are still set is the whole story behind a send timeout - it
 * says what the sender was waiting for - so it has to be readable without a
 * copy of ipc_msg.h to hand.
 */
const char *ipc_msg_flags_fmt(uint32_t flags, char *buf, uint32_t len)
{
    static const char *const names[] =
    {
        "NONBLOCK", "REQ_CFM", "WAIT_PUSH", "WAIT_ACK", "WAIT_CFM", "DONE",
    };
    uint32_t i, n = 0;

    buf[0] = '\0';
    for (i = 0; i < sizeof(names) / sizeof(names[0]); i++)
    {
        int w;

        if (!(flags & (1u << i)))
            continue;
        if ((n + 1u) >= len)
            break;
        w = snprintf(buf + n, len - n, "%s%s", n ? "|" : "", names[i]);
        if (w <= 0)
            break;
        n += (uint32_t)w;
        if (n >= len)
            break;
    }
    if (buf[0] == '\0')
        snprintf(buf, len, "-");

    return buf;
}

#if IPC_LOG_LEVEL_MAX >= IPC_LOG_INFO
/* One line per message. See the level comment in ipc_core.h. */
void ipc_msg_trace(const char *tag, uint16_t src_id, uint16_t dst_id, uint16_t seq, uint16_t len)
{
    char sb[IPC_EID_STR_LEN], db[IPC_EID_STR_LEN];
    union ipc_eid s, d;

    s.val = src_id;
    d.val = dst_id;
    ipc_trace(IPC_LOG_INFO, "%-10s %s -> %s seq=%u len=%u\n", tag,
              ipc_eid_fmt(s, sb, sizeof(sb)), ipc_eid_fmt(d, db, sizeof(db)),
              seq, len);
}
#else
#define ipc_msg_trace(...)
#endif /* IPC_LOG_LEVEL_MAX >= IPC_LOG_INFO */

uint16_t ipc_get_seq(void)
{
    uint32_t seq;

    __ASM volatile ("amoadd.w %0, %2, %1"
                    : "=r"(seq), "+A"(ipc_msg_next_seq)
                    : "r"(1)
                    : "memory");

    return (uint16_t)(((seq - 1U) % IPC_EPMSG_SEQ_MASK) + 1U);
}


static void msg_dump(const struct ipc_msg_block *msgb)
{
    char sb[IPC_EID_STR_LEN], db[IPC_EID_STR_LEN], fb[IPC_MSG_FLAGS_STR_LEN];

    ipc_trace(IPC_LOG_ERR, "  msg %s -> %s seq=%u len=%u waiting-on=%s\n",
            ipc_eid_fmt(msgb->msg.hdr.src_id, sb, sizeof(sb)),
            ipc_eid_fmt(msgb->msg.hdr.dst_id, db, sizeof(db)),
            msgb->msg.hdr.seq, msgb->msg.hdr.data_len,
            ipc_msg_flags_fmt(msgb->flags, fb, sizeof(fb)));
}

static bool msg_seq_match(uint16_t pending_seq, uint16_t resp_seq)
{
    return (pending_seq == 0) || (resp_seq == 0) || (pending_seq == resp_seq);
}

static void msg_complete(struct ipc_msg_mgmt *msg_mgmt, struct ipc_msg_block *msgb)
{
    ipc_trace(IPC_LOG_INFO, "MsgSnd complete\n");
    msgb->flags |= IPC_MSG_FLAG_DONE;
    if (msgb->flags & IPC_MSG_FLAG_NONBLOCK)
    {
#ifdef IPC_MSG_MALLOC
        msg_mgmt->free(msg_mgmt, msgb);
#endif
    }
    else
    {
        if (IPC_MSG_WAIT_COMPLETE(msgb->flags))
            rtos_task_notify(msgb->complete_param, false);
    }
}

static int32_t msg_send(struct ipc_msg_mgmt *msg_mgmt, struct ipc_msg_block *msgb, uint32_t timeout_ms)
{
    int32_t ret = -1;
    struct ipc_ccb *ccb = (struct ipc_ccb*)msg_mgmt->priv;

    if (!ipc_sendto((struct ipc_ccb*)msg_mgmt->priv, &msgb->msg, timeout_ms))
    {
        ret = 0;
#ifdef IPC_SUPPORT_MSGACK
        msg_mgmt->last_msg = (int32_t)msgb;
#endif
    }

    return ret;
}

static int32_t msg_mgmt_queue(struct ipc_msg_mgmt *msg_mgmt, struct ipc_msg_block *msgb, uint32_t timeout_ms)
{
    int32_t ret = IPC_MSG_ENO_OK;
    bool queued = false;
#ifdef IPC_SUPPORT_MSGACK
    bool defer_push = false;
    struct ipc_msg_block *last;
#endif
    if (msg_mgmt->state == IPC_MSG_MGMT_STATE_CRASHED)
    {
        ret = IPC_MSG_ENO_CRASH;
        ipc_trace(IPC_LOG_ERR, "Cmd queue crashed\n");
        goto Out;
    }

    rtos_mutex_lock(msg_mgmt->lock);
    if (!dl_list_empty(&msg_mgmt->msg_pending))
    {
        if (msg_mgmt->queue_sz == msg_mgmt->max_queue_sz)
        {
            rtos_mutex_unlock(msg_mgmt->lock);
            ret = IPC_MSG_ENO_NOMEM;
            ipc_trace(IPC_LOG_ERR, "Too many msgs (%ld) already queued\n", msg_mgmt->max_queue_sz);
            goto Out;
        }
#ifdef IPC_SUPPORT_MSGACK
        last = dl_list_entry(msg_mgmt->msg_pending.prev, struct ipc_msg_block, list);
        if (last->flags & (IPC_MSG_FLAG_WAIT_ACK | IPC_MSG_FLAG_WAIT_PUSH))
        {
            msgb->flags |= IPC_MSG_FLAG_WAIT_PUSH;
            defer_push = true;
        }
#endif
    }

#ifdef IPC_SUPPORT_MSGACK
    if (!(msg_mgmt->flag & IPC_MSG_MGMT_FLAG_IGN_ACK))
        msgb->flags |= IPC_MSG_FLAG_WAIT_ACK;
    msgb->tkn = msg_mgmt->next_tkn++;
#endif

    if (!(msgb->flags & IPC_MSG_FLAG_NONBLOCK))
        msgb->complete_param = (void*)(rtos_get_task_handle());

    dl_list_add_tail(&msg_mgmt->msg_pending, &msgb->list);
    msg_mgmt->queue_sz++;
    queued = true;
    rtos_mutex_unlock(msg_mgmt->lock);

#ifdef IPC_SUPPORT_MSGACK
    if (!defer_push)
#endif
    {
        if (msg_send(msg_mgmt, msgb, timeout_ms))
        {
            {
                char sb[IPC_EID_STR_LEN], db[IPC_EID_STR_LEN];

                ipc_trace(IPC_LOG_ERR, "MsgSnd FAIL %s -> %s seq=%u len=%u: could not push "
                        "into the peer's ring within %ums\n",
                        ipc_eid_fmt(msgb->msg.hdr.src_id, sb, sizeof(sb)),
                        ipc_eid_fmt(msgb->msg.hdr.dst_id, db, sizeof(db)),
                        msgb->msg.hdr.seq, msgb->msg.hdr.data_len, timeout_ms);
            }
            ret = IPC_MSG_ENO_NORING;
            goto Out;
        }
    }

    /*Wait*/
    if (!(msgb->flags & IPC_MSG_FLAG_NONBLOCK))
    {
        uint32_t started_ms = rtos_get_time();
        bool finite_wait = (int32_t)timeout_ms >= 0;

        ipc_trace(IPC_LOG_DBG, "MsgSnd: wait 0x%x\n", msgb->msg.hdr.src_id.val);
        for (;;)
        {
            uint32_t elapsed_ms = rtos_get_time() - started_ms;

            /* Application owners also notify this task (e.g. PM activity or
             * guard work). A notification is only a wake hint; the matching
             * CFM/ACK flags, protected by the receive lock, prove completion.
             * Never free a pending request or read its unwritten response. */
            rtos_mutex_lock(msg_mgmt->lock);
            if ((msgb->flags & IPC_MSG_FLAG_DONE) &&
                IPC_MSG_WAIT_COMPLETE(msgb->flags))
            {
                rtos_mutex_unlock(msg_mgmt->lock);
                break;
            }
            if (finite_wait && elapsed_ms >= timeout_ms)
            {
                msg_complete(msg_mgmt, msgb);
                ret = IPC_MSG_ENO_TIMEOUT;
                rtos_mutex_unlock(msg_mgmt->lock);
                ipc_trace(IPC_LOG_ERR, "MsgSnd: timeout src: 0x%x dst: 0x%x\n",
                        msgb->msg.hdr.src_id.val, msgb->msg.hdr.dst_id.val);
                msg_dump(msgb);
                break;
            }
            rtos_mutex_unlock(msg_mgmt->lock);

            /* Keep one deadline even if unrelated notifications keep coming. */
            (void)rtos_task_wait_notification(finite_wait
                ? (int32_t)(timeout_ms - elapsed_ms) : -1);
        }
    }
    else if (msgb->resp)
    {
        /*Will be released by "msg_complete" later */
        return ret;
    }

Out:
    if (!queued)
    {
#ifdef IPC_MSG_MALLOC
        rtos_mutex_lock(msg_mgmt->lock);
        dl_list_add(&msg_mgmt->msg_pool, &msgb->list);
        rtos_mutex_unlock(msg_mgmt->lock);
#endif
        return ret;
    }

#ifdef IPC_MSG_MALLOC
    msg_mgmt->free(msg_mgmt, msgb);
#else
    rtos_mutex_lock(msg_mgmt->lock);
    dl_list_del(&msgb->list);
    msg_mgmt->queue_sz--;
    rtos_mutex_unlock(msg_mgmt->lock);
#endif
    return ret;
}

#ifdef IPC_SUPPORT_MSGACK
static int32_t msg_mgmt_llind(struct ipc_msg_mgmt *msg_mgmt, struct ipc_msg_block *msgb)
{
    struct ipc_msg_block *cur, *acked = NULL, *next = NULL;

    rtos_mutex_lock(msg_mgmt->lock);
    dl_list_for_each(cur, &msg_mgmt->msg_pending, struct ipc_msg_block, list) {
        if (!acked) {
            if (cur->tkn == msgb->tkn) {
                if (cur != msgb) {
                    msg_dump(msgb);
                }
                acked = cur;
                continue;
            }
        }
        if (cur->flags & IPC_MSG_FLAG_WAIT_PUSH) {
                next = cur;
                break;
        }
    }
    if (!acked) {
        ipc_trace(IPC_LOG_ERR, "Error: acked msg not found\n");
    } else {
        ipc_trace(IPC_LOG_INFO, "ACK:%d\n", msgb->id);
        msg->flags &= ~IPC_MSG_FLAG_WAIT_ACK;
        if (IPC_MSG_WAIT_COMPLETE(msgb->flags))
            msg_complete(msg_mgmt, msgb);
    }
    if (next) {
        next->flags &= ~IPC_MSG_FLAG_WAIT_PUSH;
        msg_send(msg_mgmt, next, IPC_MSG_TIMEOUT_MS);
    }
    rtos_mutex_unlock(msg_mgmt->lock);

    return 0;
}
#endif

static int32_t msg_mgmt_msgind(struct ipc_msg_mgmt *msg_mgmt, struct ipc_msg_desc *msg)
{
    int32_t found = 0;
    struct ipc_msg_block *pending;

    ipc_msg_trace("MsgInd", msg->hdr.src_id.val, msg->hdr.dst_id.val,
                  msg->hdr.seq, msg->hdr.data_len);
    rtos_mutex_lock(msg_mgmt->lock);
    dl_list_for_each(pending, &msg_mgmt->msg_pending, struct ipc_msg_block, list)
    {
        ipc_msg_trace("  pending", pending->msg.hdr.src_id.val, pending->msg.hdr.dst_id.val,
                      pending->msg.hdr.seq, pending->msg.hdr.data_len);
        if ((pending->msg.hdr.src_id.val == msg->hdr.dst_id.val) &&
            (pending->msg.hdr.dst_id.val == msg->hdr.src_id.val) &&
            msg_seq_match(pending->msg.hdr.seq, msg->hdr.seq) &&
            (pending->flags & IPC_MSG_FLAG_WAIT_CFM))
        {
            ipc_trace(IPC_LOG_INFO, "MsgInd match seq=%u\n", msg->hdr.seq);
            found = 1;
            pending->flags &= ~IPC_MSG_FLAG_WAIT_CFM;

            if (msg->hdr.data_len > IPC_MSG_LEN_MAX)
                msg->hdr.data_len = IPC_MSG_LEN_MAX;

            ipc_trace(IPC_LOG_DBG, "MsgInd: end\n");
            if (pending->resp && msg->hdr.data_len)
            {
#ifdef IPC_MSG_SEGMENT
                int32_t i = 0;
                uint16_t len = 0;
                void **ptr = &msg->data;

                do
                {
                    memcpy((pending->resp + len), ptr[i], IPC_GET_EPMSG_LEN(ptr[i]));
                    len += IPC_GET_EPMSG_LEN(ptr[i]);
                    ipc_trace(IPC_LOG_DBG, "msg seg[%d]: %d\n", i, len);
                } while ((len < msg->hdr.total_len) && (++i < (IPC_MSG_SEGMENT_MAX)));
#else
                memcpy(pending->resp, msg->data, msg->hdr.data_len);
#endif
            }

            if (IPC_MSG_WAIT_COMPLETE(pending->flags))
            {
                msg_complete(msg_mgmt, pending);
            }
            break;
        }
#if IPC_LOG_LEVEL_MAX >= IPC_LOG_WARN
        else if ((pending->msg.hdr.src_id.val == msg->hdr.dst_id.val) &&
                 (pending->msg.hdr.dst_id.val == msg->hdr.src_id.val))
        {
            char fb[IPC_MSG_FLAGS_STR_LEN];

            /*
             * Same pair of endpoints, but this reply does not belong to the
             * request that is waiting: either the sequence numbers differ
             * (a late reply to a request that already timed out) or the
             * request is not in WAIT_CFM. Both show up as a caller-side
             * timeout, so say which one it was.
             */
            ipc_trace(IPC_LOG_WARN, "MsgInd STALE reply: seq %u arrived, pending seq %u state=%s\n",
                    msg->hdr.seq, pending->msg.hdr.seq,
                    ipc_msg_flags_fmt(pending->flags, fb, sizeof(fb)));
        }
#endif
    }
    rtos_mutex_unlock(msg_mgmt->lock);
#if IPC_LOG_LEVEL_MAX >= IPC_LOG_INFO
    if (!found)
    {
        ipc_msg_trace("MsgInd fwd", IPC_INVALID_MSG_ID, msg->hdr.dst_id.val,
                      msg->hdr.seq, msg->hdr.data_len);
    }
#endif
    return found;
}

static void msg_mgmt_print(struct ipc_msg_mgmt *msg_mgmt)
{
    struct ipc_msg_block *cur;

    rtos_mutex_lock(msg_mgmt->lock);
    ipc_trace(IPC_LOG_DBG, "q_sz/max: %2ld / %2ld\n",
             msg_mgmt->queue_sz, msg_mgmt->max_queue_sz);
    dl_list_for_each(cur, &msg_mgmt->msg_pending, struct ipc_msg_block, list) {
        msg_dump(cur);
    }
    rtos_mutex_unlock(msg_mgmt->lock);
}

static void msg_mgmt_drain(struct ipc_msg_mgmt *msg_mgmt)
{
    struct ipc_msg_block *cur, *nxt;

    rtos_mutex_lock(msg_mgmt->lock);
    dl_list_for_each_safe(cur, nxt, &msg_mgmt->msg_pending, struct ipc_msg_block, list) {
        dl_list_del(&cur->list);
        msg_mgmt->queue_sz--;
        if (!(cur->flags & IPC_MSG_FLAG_NONBLOCK))
            rtos_task_notify(cur->complete_param, false);
    }
    rtos_mutex_unlock(msg_mgmt->lock);
}
#ifdef IPC_MSG_MALLOC
static struct ipc_msg_block* msg_mgmt_alloc(struct ipc_msg_mgmt *mgmt)
{
    struct ipc_msg_block *msg = NULL;

    rtos_mutex_lock(mgmt->lock);
    msg = dl_list_first(&mgmt->msg_pool, struct ipc_msg_block, list);
    if (msg)
    {
        dl_list_del(&msg->list);
        memset(msg, 0, sizeof(struct ipc_msg_block));
    }
    rtos_mutex_unlock(mgmt->lock);
    ipc_trace(IPC_LOG_DBG, "MsgAlloc: %p\n", msg);

    return msg;
}

static void msg_mgmt_free(struct ipc_msg_mgmt *mgmt, struct ipc_msg_block *msgb)
{
    if (msgb)
    {
        rtos_mutex_lock(mgmt->lock);
        dl_list_del(&msgb->list);
        mgmt->queue_sz--;
#ifdef IPC_MSG_MALLOC
        dl_list_add(&mgmt->msg_pool, &msgb->list);
#endif
        rtos_mutex_unlock(mgmt->lock);
        ipc_trace(IPC_LOG_DBG, "MsgFree: %p\n", msgb);
    }
}
#endif
struct ipc_msg_mgmt* ipc_msg_mgmt_init(void *priv, uint32_t pool_size)
{
    uint32_t i;
    struct ipc_msg_block *msg  = NULL;
    struct dl_list *pool = NULL;
    struct dl_list *item = NULL;

    dl_list_init(&msg_mgmt_env.msg_pending);
#ifdef IPC_MSG_MALLOC
    dl_list_init(&msg_mgmt_env.msg_pool);
#endif
    rtos_mutex_create(&msg_mgmt_env.lock);
    msg_mgmt_env.max_queue_sz = pool_size;
    msg_mgmt_env.queue  = msg_mgmt_queue;
    msg_mgmt_env.print  = msg_mgmt_print;
//    msg_mgmt_env.drain  = msg_mgmt_drain;
#ifdef IPC_SUPPORT_MSGACK
    msg_mgmt_env.llind  = msg_mgmt_llind;
#endif
    msg_mgmt_env.msgind = msg_mgmt_msgind;
#ifdef IPC_MSG_MALLOC
    msg_mgmt_env.alloc  = msg_mgmt_alloc;
    msg_mgmt_env.free   = msg_mgmt_free;
#endif
    msg_mgmt_env.priv   = priv;

#ifdef IPC_MSG_MALLOC
    msg_mgmt_env.msg_mem = rtos_malloc(sizeof(struct ipc_msg_block) * pool_size);
    msg = (struct ipc_msg_block*)(msg_mgmt_env.msg_mem);
    if (msg == NULL)
    {
        ipc_trace(IPC_LOG_ERR, "%s: failed to malloc\n",__func__);
        return NULL;
    }

    pool = &msg_mgmt_env.msg_pool;
    for (i = 0; i < pool_size; i++)
    {
        item = &msg[i].list;
        dl_list_add(pool, item);
    }
#endif
    return &msg_mgmt_env;
}

/**
 *
 */
void ipc_msg_mgmt_deinit(struct ipc_msg_mgmt *msg_mgmt)
{
    msg_mgmt->print(msg_mgmt);
    msg_mgmt->drain(msg_mgmt);
    msg_mgmt->print(msg_mgmt);
#ifdef IPC_MSG_MALLOC
    if (msg_mgmt->msg_mem)
        rtos_free(msg_mgmt->msg_mem);
#endif
    memset(msg_mgmt, 0, sizeof(*msg_mgmt));
}

int32_t ipc_msg_send(struct ipc_ep *ep, void *data, uint32_t len, void *resp, uint32_t timeout_ms)
{
#ifdef IPC_MSG_MALLOC
    struct ipc_msg_block *msgb = NULL;
#else
    struct ipc_msg_block msg_block;
    struct ipc_msg_block *msgb = &msg_block;
#endif
    struct ipc_msg_desc msg;

    msg.hdr.dst_id   = ep->remote_eid;
    msg.hdr.src_id   = ep->local_eid;
    msg.hdr.flags    = 0;
    msg.hdr.seq      = resp ? ipc_get_seq() : 0;
    msg.hdr.data_len = len;
    msg.data = data;
#ifdef IPC_MSG_MALLOC
    msgb = msg_mgmt_env.alloc(&msg_mgmt_env);
    if (msgb == NULL)
    {
        ipc_trace(IPC_LOG_ERR, "Failed to malloc msg\n");
        return -1;
    }
#endif

    msgb->msg  = msg;
    msgb->resp = resp;
    msgb->complete_param = NULL;

    if (resp)
        msgb->flags = IPC_MSG_FLAG_WAIT_CFM;
    else
        msgb->flags = IPC_MSG_FLAG_NONBLOCK;

    ipc_msg_trace("MsgSnd", msg.hdr.src_id.val, msg.hdr.dst_id.val,
                  msg.hdr.seq, msg.hdr.data_len);
    return msg_mgmt_queue(&msg_mgmt_env, msgb, timeout_ms);
}

int32_t ipc_msg_push_to(uint32_t local_chan, uint32_t remote_chan,
                        uint32_t ep_idx, int32_t len, void *data)
{
    struct ipc_msg_desc desc;
    struct ipc_ccb *ccb;

    ccb = ipc_get_ccb(remote_chan, CHAN_REMOTE);
    if (ccb == NULL)
        return -1;

    desc.hdr.dst_id   = ipc_get_peer_eid(remote_chan, ep_idx);
    desc.hdr.src_id   = ipc_get_eid(local_chan, ep_idx);
    desc.hdr.flags    = 0;
    desc.hdr.seq      = 0;
    desc.hdr.data_len = len;
    desc.data         = data;

    return (ipc_sendto(ccb, &desc, IPC_TIMEOUT) == IPC_ERR_OK) ? 0 : -1;
}

int32_t ipc_msg_process(void *msg)
{
    return msg_mgmt_env.msgind(&msg_mgmt_env, msg);
}

void ipc_msg_print(void)
{
    msg_mgmt_env.print(&msg_mgmt_env);
}

/*
 * ipc_msg_release  - 当应用从ipc ring buffer中接收到一条消息后，还会占用ring buffer。处理完消息后将buffer重新放入ipc ring中
 *
 * @param chan      - 接收消息的ipc channel
 * @param msg       - 消息指针
 *
 * @return       - 无
 *
 */
void ipc_msg_release(uint32_t chan, void *msg)
{
    struct ipc_ccb *ccb;

    ccb = ipc_get_ccb(chan, CHAN_LOCAL);
    if (ccb)
        ipc_free_rbuffer(ccb, msg, 0);
}

/*
 * ipc_msg_reply    - 接收到一条消息后，回复一条消息。用于接收到一条消息后，记录src_id和dst_id，然后直接回复，不用去判断channel和ep了
 *
 * @param dst_id    - 消息接收端的id，包含了channel id和ep id，来自接收消息
 * @param src_id    - 消息放送端的id，包含了channel id和ep id，来自接收消息
 * @param len       - 消息长度
 * @param data      - 消息指针
 *
 * @return          - 0 成功，1 失败
 *
 */
int32_t ipc_msg_reply(uint16_t dst_id, uint16_t src_id, uint16_t seq, int32_t len, void *data)
{
    int32_t ret = 0;
    struct ipc_msg_desc desc;
    struct ipc_ccb *ccb;
    union ipc_eid dst = (union ipc_eid)dst_id;

    /*
     * dst_id here is the src_id of the message being answered, so by
     * construction it names an endpoint on the peer. Any other core in it
     * means this eid is not one the peer produced - stale, looped back or
     * corrupted - so drop the reply instead of sending it somewhere
     * arbitrary. This is what the core field in an eid buys on a two-core
     * part: not routing, but the ability to notice a wrong address at all.
     */
    if (IPC_EID_CORE(dst) != IPC_PEER_HARTID)
        return -1;

    ccb = ipc_get_ccb((uint32_t)dst.id.chan, CHAN_REMOTE);
    if (ccb)
    {
        desc.hdr.dst_id   = dst;
        desc.hdr.src_id   = (union ipc_eid)src_id;
        desc.hdr.flags    = 0;
        desc.hdr.seq      = seq;
        desc.hdr.data_len = len;
        desc.data = data;
        if (ipc_sendto(ccb, &desc, IPC_TIMEOUT) != IPC_ERR_OK)
            ret = -1;
    }

    return ret;
}
