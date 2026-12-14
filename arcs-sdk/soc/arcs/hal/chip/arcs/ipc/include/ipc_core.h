/**
 ****************************************************************************************
 *
 * Copyright (C) ListenAI 2024
 *
 *
 ****************************************************************************************
*/
#ifndef _IPC_CORE_H_
#define _IPC_CORE_H_

#include <stdbool.h>
#include "log_print.h"
#include "co_dl_list.h"
#include "rtos_al.h"
#include "ipc_types.h"
#include "ipc_platform.h"
#include "ipc_queue.h"


#define IPC_STATS

#if !defined(TASK_CREATE_STATIC) || (TASK_CREATE_STATIC == 0)
#ifndef IPC_MSG_SEGMENT
#error "`IPC_MSG_SEGMENT` must be enabled if `TASK_CREATE_STATIC` is not enabled."
#endif
#endif

/*
 * IPC log levels.
 *
 * Same ladder and numbering as CLOG_LEVEL_* in log_print.h, but with its own
 * threshold: looking into the IPC core should not mean turning the whole
 * system's logging up.
 *
 * The level ladder, IPC_DEBUG and IPC_LOG_LEVEL_MAX live in ipc_types.h:
 * the CLI that adjusts the threshold is built outside this module and only
 * sees the public headers. What stays here is the machinery.
 */

/* Runtime threshold, never above IPC_LOG_LEVEL_MAX. */
extern uint32_t ipc_log_level;

/*
 * One line of IPC log, at a level.
 *
 * Replaces ipc_err / ipc_dbg / ipc_info: which layer a line belongs to is now
 * written at the call site instead of being encoded in which of three macros
 * was reached for.
 *
 * The IPC_LOG_LEVEL_MAX test folds at compile time, so a line above the
 * ceiling costs nothing at all - no branch, no string in flash.
 *
 * Every line is prefixed with "[ipc] " so a mixed log can be grepped, and
 * every line must be produced by ONE call: logDbg() output from other tasks
 * interleaves, so a line assembled from several calls comes out shredded.
 * ipc_eid_fmt() exists to make that possible - it renders into a caller's
 * buffer and returns it, so an eid can be a plain %s argument.
 */
#define ipc_trace(lvl, fmt, ...)                                        \
    do {                                                                \
        if (((lvl) <= IPC_LOG_LEVEL_MAX) && (ipc_log_level >= (lvl)))   \
            logDbg("[ipc] " fmt, ##__VA_ARGS__);                        \
    } while (0)

/* A dump the user explicitly asked for: prints whatever the level. */
#define ipc_print(fmt, ...)   logDbg(fmt, ##__VA_ARGS__)

#define IPC_POLL_SHORT_INTERVAL_MS               1
#define IPC_POLL_LONG_INTERVAL_MS                2
/* Longest "CHAN_WIFI_TX/EP_MRPC_SRV_TEST@c7" plus NUL, rounded up. */
#define IPC_EID_STR_LEN                          36
/* Longest "NONBLOCK|REQ_CFM|WAIT_PUSH|WAIT_ACK|WAIT_CFM|DONE" plus NUL. */
#define IPC_MSG_FLAGS_STR_LEN                    52

/*
 * Channel and endpoint names, indexed by the enums in ipc_types.h. Bounds
 * check against IPC_CHAN_MAX / IPC_EP_MAX before indexing: an id off the
 * wire is not trusted to be in range.
 */
extern const char *ipc_chan_str[];
extern const char *ipc_eid_str[];


#define IPC_CCB_CHAN_NAME(ccb)                                          \
    (((ccb)->chan < IPC_CHAN_MAX) ? ipc_chan_str[(ccb)->chan] : "CHAN?")
#define IPC_CCB_SIDE_NAME(ccb)                                          \
    (((ccb)->flags & IPC_CHAN_FLAGS_REMOTE) ? "remote" : "local")

#define IPC_INVALID_MSG_ID                       0xFFFF

#ifdef IPC_STATS
#define IPC_STAT(ccb, trx, filed) {\
                                GLOBAL_INT_DISABLE();\
                                ccb->stats.trx.filed++; \
                                GLOBAL_INT_RESTORE();\
                             }
#else
#define IPC_STAT(ccb, filed)
#endif

#define IPC_ASSERT(expr) \
    if ((expr) != true) { \
        CLOGD("IPC_ASSERT: %s: %d" "\n", __FUNCTION__, __LINE__); \
        while(1); \
    }

#ifdef IPC_STATS
struct rxq_stats
{
    uint32_t rx_ok;
    uint32_t rx_retry;
    uint32_t rx_int;
    uint16_t rxq_avail_rd_idx;
    uint16_t rxq_avail_wr_idx;
    uint16_t rxq_ready_rd_idx;
    uint16_t rxq_ready_wr_idx;
};

struct txq_stats
{
    uint32_t tx_ok;
    uint32_t tx_retry;
    uint32_t tx_failed;
    uint32_t send_signal;
    uint16_t txq_avail_rd_idx;
    uint16_t txq_avail_wr_idx;
    uint16_t txq_ready_rd_idx;
    uint16_t txq_ready_wr_idx;
};

struct ipc_stats
{
    uint16_t q_num;
    uint16_t q_size;
    union
    {
        struct rxq_stats rx;
        struct txq_stats tx;
    };
};
#endif


typedef int32_t (*ipc_chan_callback_t)(void *ccb, void *param);

struct ipc_chan_priv
{
    ipc_chan_callback_t callback;
    void *cb_param;
    struct dl_list epts;
};

/*ipc channel control block*/
struct ipc_ccb
{
    struct dl_list list;
    struct ipc_queue *vq;
    ipc_lock_t lock_for_ready; /*Lock for updating ready index*/
    uint32_t flags;
    uint32_t chan;
    uint32_t irq;
    uint32_t owner;
    struct ipc_chan_priv *priv;
#ifdef IPC_STATS
    struct ipc_stats stats;
#endif
};

/*
 * State of the IPC core protocol on this hart.
 *
 * Core only: the two signal words it was handed, the channels registered on
 * it, and its counters. Everything that belongs to the LINK - the shared
 * region, the published config, link state, the link's own channels - lives
 * in ipc_link.c, which is the layer that knows what a link is. ipc_core.c
 * deliberately cannot see the shared region layout; ipc_init() hands it the
 * two signal words and nothing more.
 */
struct ipc_env_tag
{
    volatile struct ipc_signal *local_signal;   /* signals we are sent */
    volatile struct ipc_signal *remote_signal;  /* signals we raise    */

    /* Every channel registered here, split by which end this hart owns. */
    struct dl_list local_chans;    /* we receive on these     */
    struct dl_list remote_chans;   /* we only send into these */
#ifdef IPC_STATS
    uint32_t rx_irq_cnt;
#endif
};

#ifdef IPC_STATS
struct ipc_env_tag* ipc_get_ep_dump(void);
#endif
void ipc_init(volatile struct ipc_signal *local, volatile struct ipc_signal *remote);
void ipc_irq_enable(void);
struct ipc_queue* ipc_get_queue(volatile struct vring_hdr *vring);

struct ipc_ccb* ipc_chan_create(int32_t chan, struct ipc_queue *rxq, ipc_chan_callback_t cb, void *cb_param, uint32_t flags);
uint8_t* ipc_get_tbuffer(struct ipc_ccb *ccb, uint16_t *size, uint32_t timeout);
int32_t ipc_send_tbuffer(struct ipc_ccb *ccb, struct ipc_msg_desc *desc);
int32_t ipc_sendto(struct ipc_ccb *ccb, struct ipc_msg_desc *desc, uint32_t timeout);
int32_t ipc_send(struct ipc_ccb *ccb, void *data, int32_t size, uint32_t timeout);
int32_t ipc_free_rbuffer(struct ipc_ccb *ccb, uint8_t *buffer, int32_t size);
uint8_t* ipc_get_rbuffer(struct ipc_ccb *ccb, struct ipc_msg_desc *desc, uint32_t timeout);
int32_t ipc_recvfrom(struct ipc_ccb *ccb, struct ipc_msg_desc *desc, uint32_t timeout);
int32_t ipc_buf_full(struct ipc_ccb *ccb);
uint32_t ipc_get_signal_state(void);
/*
 * Build the eid of endpoint idx on channel chan.
 *
 * Two functions rather than a core argument, because there are only two
 * answers: the endpoint lives on this core, or on the peer. Which one is
 * never a runtime choice, so making it a parameter would only invite getting
 * it backwards. A src_id names an endpoint here, a dst_id names one there.
 */
union ipc_eid ipc_get_eid(uint32_t chan, uint32_t idx);
union ipc_eid ipc_get_peer_eid(uint32_t chan, uint32_t idx);
uint16_t ipc_get_seq(void);
struct ipc_ccb *ipc_get_ccb(uint32_t chan, int32_t type);
void ipc_status_set(struct ipc_ccb *ccb, uint32_t status);
#endif
