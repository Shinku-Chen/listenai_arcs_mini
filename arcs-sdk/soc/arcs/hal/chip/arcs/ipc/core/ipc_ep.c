
#include <string.h>
#include <stdbool.h>
#include <rtos_al.h>
#include "ipc_msg.h"
#include "ipc_ep.h"

struct ipc_ep* ipc_ep_register(uint32_t ipc_chan_local,  uint32_t ipc_chan_remote, uint32_t local_eid, uint32_t remote_eid, ipc_ep_handler_t handler, void *arg)
{
    int32_t ret = -1;
    struct ipc_ep *entry = NULL;
    struct ipc_ccb *ccb;

    ipc_trace(IPC_LOG_DBG, "EP reg    chan %s ep %u <-> chan %s ep %u\n",
            (ipc_chan_local < IPC_CHAN_MAX) ? ipc_chan_str[ipc_chan_local] : "CHAN?",
            local_eid,
            (ipc_chan_remote < IPC_CHAN_MAX) ? ipc_chan_str[ipc_chan_remote] : "CHAN?",
            remote_eid);
    if ((ccb = ipc_get_ccb(ipc_chan_local, CHAN_LOCAL)))
    {
        entry = rtos_malloc(sizeof(struct ipc_ep));
        if (entry)
        {
            entry->local_eid  = ipc_get_eid(ipc_chan_local, local_eid);
            entry->remote_eid = ipc_get_peer_eid(ipc_chan_remote, remote_eid);
            entry->handler    = handler;
            entry->arg        = arg;
            GLOBAL_INT_DISABLE();
            dl_list_add(&ccb->priv->epts, &entry->list);
            GLOBAL_INT_RESTORE();
        }
    }

    return entry;
}

void ipc_ep_unregister(struct ipc_ep *ep)
{
    if (ep)
    {
        dl_list_del(&ep->list);
        rtos_free(ep);
    }
}

int32_t ipc_ep_process(struct ipc_ccb *ccb, struct ipc_msg_desc *desc)
{
    int32_t ret = IPC_MSG_RELEASE;
    struct ipc_ep *cur;
    int32_t got = 0;

    dl_list_for_each(cur, &ccb->priv->epts, struct ipc_ep, list)
    {
        ipc_trace(IPC_LOG_VERBOSE, "EP try    0x%04x vs dst 0x%04x\n",
                  cur->local_eid.val, desc->hdr.dst_id.val);
        if (cur->local_eid.val == desc->hdr.dst_id.val)
        {
            got = 1;
            if (cur->handler)
            {
                ret = cur->handler(desc, cur->arg);
            }
            else
            {
                char db[IPC_EID_STR_LEN];

                ipc_trace(IPC_LOG_ERR, "RX DROP %s: endpoint is registered but has no handler\n",
                        ipc_eid_fmt(desc->hdr.dst_id, db, sizeof(db)));
            }
            break;
        }
    }

    if (!got)
    {
        char sb[IPC_EID_STR_LEN], db[IPC_EID_STR_LEN];

        ipc_trace(IPC_LOG_ERR, "RX DROP %s -> %s seq=%u len=%u: no endpoint registered on chan %s/%s\n",
                ipc_eid_fmt(desc->hdr.src_id, sb, sizeof(sb)),
                ipc_eid_fmt(desc->hdr.dst_id, db, sizeof(db)),
                desc->hdr.seq, desc->hdr.data_len, IPC_CCB_CHAN_NAME(ccb), IPC_CCB_SIDE_NAME(ccb));
    }

    return ret;
}

int32_t ipc_ep_queue_rx_cb(struct ipc_msg_desc *desc, void *arg)
{
    rtos_queue queue = (rtos_queue)arg;

    if (rtos_queue_write(queue, desc, 0, false))
        return IPC_MSG_RELEASE;

    return IPC_MSG_HOLD;
}
