/**
 ****************************************************************************************
 *
 * @file ipc_types.h
 *
 * @brief Public IPC wire-format types and IDs shared by AP/CP.
 *
 * Copyright (C) ListenAI 2026
 *
 ****************************************************************************************
 */
#ifndef _IPC_TYPES_H_
#define _IPC_TYPES_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define IPC_MSG_SEGMENT
#define IPC_MSG_SEGMENT_MAX                       3

#if defined(IPC_MSG_SEGMENT) && (IPC_MSG_SEGMENT_MAX < 2)
#error "IPC_MSG_SEGMENT_MAX should >= 2"
#endif

#define CO_BIT(pos)                               (1UL << (pos))

#define IPC_ERR_OK                                (0)
#define IPC_ERR_INVALID                           (-1)
#define IPC_ERR_NO_MEM                            (-2)
#define IPC_ERR_BUFF_SIZE                         (-3)
#define IPC_ERR_PARAM                             (-4)
#define IPC_ERR_TIMEOUT                           (-5)
#define IPC_ERR_NO_BUFF                           (-6)
#define IPC_ERR_NOT_READY                         (-7)

#define IPC_CHAN_FLAGS_NO_LOCK                    0x00000001
#define IPC_CHAN_FLAGS_USER_MODE                  0x00000002
#define IPC_CHAN_FLAGS_SIGNAL                     0x00000004
#define IPC_CHAN_FLAGS_REMOTE                     0x80000000

#define CHAN_LOCAL                                0
#define CHAN_REMOTE                               1

#define IPC_TIMEOUT                               200

/*
 * Master switch for the IPC debug machinery: the leveled log above
 * IPC_LOG_ERR, and the "ipc_log" CLI command that adjusts it at runtime.
 *
 * With it off, the failure lines still compile. That is deliberate - a field
 * log has to be able to explain a timeout on its own, which is the whole
 * reason those lines carry the message, the channel and the ring state - but
 * nothing above them is built.
 */
//#define IPC_DEBUG

/*
 * IPC log levels.
 *
 * Same ladder and numbering as CLOG_LEVEL_* in log_print.h, but with its own
 * threshold: looking into the IPC core should not mean turning the whole
 * system's logging up.
 *
 * The level says which LAYER a line comes from, not how loudly it shouts:
 *
 *   ERR / WARN - something did not get through, or only got through after a
 *                retry. Worth printing whichever layer it came from.
 *   INFO       - the upper layer: mrpc calls and message flow, roughly one
 *                line per message. This is the granularity someone asking
 *                "why did my request not arrive" actually wants.
 *   DBG        - the core protocol: channels created, endpoints registered,
 *                buffers handed out.
 *   VERBOSE    - the core hot path: per-buffer bookkeeping, retry polling,
 *                the receive interrupt. Loud enough to change timing.
 *
 * So the default threshold shows failures plus the message flow, and raising
 * it walks down into the core instead of sideways into more of the same.
 */
#define IPC_LOG_NONE                              0
#define IPC_LOG_ERR                               1
#define IPC_LOG_WARN                              2
#define IPC_LOG_INFO                              3
#define IPC_LOG_DBG                               4
#define IPC_LOG_VERBOSE                           5


#ifndef IPC_LOG_LEVEL_MAX
#ifdef IPC_DEBUG
#define IPC_LOG_LEVEL_MAX                         IPC_LOG_VERBOSE
#else
#define IPC_LOG_LEVEL_MAX                         IPC_LOG_ERR
#endif
#endif

#define IPC_DBG_STATUS_ACTIVE                     1
#define IPC_DBG_STATUS_SLEEP                      0

/*
 * This core and its peer, as physical harts. Used to tell the platform layer
 * which core an interrupt is aimed at; nothing above the platform layer needs
 * to know.
 */
#if defined(BOOT_HARTID) && (BOOT_HARTID == 1)
#define IPC_LOCAL_HARTID                          1
#define IPC_PEER_HARTID                           0
#else
#define IPC_LOCAL_HARTID                          0
#define IPC_PEER_HARTID                           1
#endif

#define IPC_SIG_LINKUP                            0x00000001
#define IPC_SIG_HALT                              0x00000002
#define IPC_SIG_PRINT                             0x00000004
#define IPC_SIG_VRTC_SET                          0x00000008
#define IPC_SIG_VRTC_ALERT                        0x00000010
#define IPC_SIG_ENTER_IDLE                        0x00000020
#define IPC_SIG_WAKEUP                            0x00000040
#define IPC_SIG_SERVICES_READY                    0x00000080

#define IPC_CHAN_ANY                              (-1)
#define IPC_EP_ANY                                (-1)

/*
 * union ipc_eid bit layout.
 *
 * An eid is 16 bits on the wire: a channel byte, and a byte that packs the
 * endpoint index together with the id of the core that OWNS that endpoint.
 * Only 7 of the 16 bits were ever in use (IPC_CHAN_MAX is 5, IPC_EP_MAX is
 * 10), so the core fits without growing union ipc_eid or struct
 * ipc_epmsg_hdr.
 *
 * What the core buys on a two-core part is not routing - there is only one
 * peer to route to - but the fact that an eid is now unique across both
 * cores instead of only within one. A dst_id built for hart 0 cannot match
 * an endpoint registered on hart 1, so a looped-back, stale or corrupted eid
 * is rejected instead of being delivered to the same-numbered endpoint on
 * the wrong side. Every existing comparison got this for free, because eids
 * are matched whole, on .val.
 *
 * The core id is the absolute hart id, the same number on both sides.
 *
 * Masks and shifts rather than bitfields: this is a wire layout and bitfield
 * packing order is not fixed by the language.
 *
 * IPC_EP_ANY (-1) masks down to IPC_EID_EP_ANY, so a wildcard endpoint stays
 * a wildcard.
 */
#define IPC_EID_EP_OFFSET                         0
#define IPC_EID_EP_MASK                           0x1FU  /* 0..30, 31 = any */
#define IPC_EID_CORE_OFFSET                       5
#define IPC_EID_CORE_MASK                         0x07U  /* up to 8 cores */
#define IPC_EID_EP_ANY                            IPC_EID_EP_MASK

/* Endpoint index and owning core of an eid. */
#define IPC_EID_EP(eid)                           \
    ((uint8_t)(((eid).id.ep_core >> IPC_EID_EP_OFFSET) & IPC_EID_EP_MASK))
#define IPC_EID_CORE(eid)                         \
    ((uint8_t)(((eid).id.ep_core >> IPC_EID_CORE_OFFSET) & IPC_EID_CORE_MASK))

/*
 * IPC message buffers are smaller than 1024 bytes, so the high bits of the
 * per-segment length can carry a request sequence without changing the shared
 * memory layout. len occupies the low 10 bits (0x3FF = 1023), seq the high
 * 6 bits (0x3F = 63, range 1..63).
 */
#define IPC_EPMSG_LEN_MASK                        0x03FFU
#define IPC_EPMSG_SEQ_MASK                        0x003FU
#define IPC_EPMSG_SEQ_SHIFT                       10U
#define IPC_EPMSG_PACK_LEN_SEQ(len, seq)          \
    ((uint16_t)((((uint16_t)(seq) & IPC_EPMSG_SEQ_MASK) << IPC_EPMSG_SEQ_SHIFT) | \
                ((uint16_t)(len) & IPC_EPMSG_LEN_MASK)))
#define IPC_EPMSG_GET_LEN(epmsg)                  ((uint16_t)((epmsg)->hdr.len & IPC_EPMSG_LEN_MASK))
#define IPC_EPMSG_GET_SEQ(epmsg)                  ((uint16_t)(((epmsg)->hdr.len >> IPC_EPMSG_SEQ_SHIFT) & IPC_EPMSG_SEQ_MASK))

/*
 * IPC channel IDs.
 *
 * A channel is BIDIRECTIONAL: one logical flow with a receive queue at each
 * end. Both ends share the channel id; which end is meant is decided by the
 * caller, not by the id - ipc_chan_create() takes IPC_CHAN_FLAGS_REMOTE and
 * ipc_get_ccb() takes CHAN_LOCAL / CHAN_REMOTE. So WIFI_TX names the pair
 * (txdesc towards the MAC, txcfm back), not one direction of it.
 *
 * A channel id is a pure logical name: it is the wire value carried in
 * union ipc_eid, and nothing else. It does NOT encode an interrupt number,
 * a direction, or which core owns an end.
 *
 *   - Interrupt number is not part of this id at all: it comes from the
 *     IPC_CHAN_IRQ_* defaults in ipc_platform.h, which a project may
 *     override, and ipc_platform_irq_trigger() turns it into a mailbox
 *     bit for the target hart.
 *   - Ownership is not encoded at all: whichever core calls ipc_chan_create()
 *     without IPC_CHAN_FLAGS_REMOTE receives on its end of the channel.
 *
 * INVARIANT: chan + ep is unique WITHIN ONE CORE, not globally. Both cores
 * use the same channel id for the two ends of a channel, and a message is
 * matched against the receiving core's own local endpoint list, so the same
 * chan + ep legitimately names a different queue on each core. Every ccb
 * lookup must therefore say CHAN_LOCAL or CHAN_REMOTE; none may infer a
 * direction from the id.
 *
 * The eid VALUE is globally unique even though chan + ep is not, because it
 * also carries the owning core - see union ipc_eid below.
 *
 * These values are on the wire: both cores must be built and flashed from the
 * same enum.
 */
enum
{
    IPC_CHAN_MSG,       /* generic messages and MRPC, both directions */
    IPC_CHAN_SIGNAL,    /* signal words */
    IPC_CHAN_WIFI_TX,   /* host -> MAC: txdesc,  MAC -> host: txcfm */
    IPC_CHAN_WIFI_RX,   /* MAC -> host: rxdesc,  host -> MAC: rxcfm */
    IPC_CHAN_BT,        /* host -> ctrl: h2c,    ctrl -> host: c2h */
    IPC_CHAN_MAX,
};

enum
{
    IPC_EP_IND,
    IPC_EP_MRPC_SRV,
    IPC_EP_MRPC_CLT,
    IPC_EP_MRPC_SRV_TEST,
    IPC_EP_MRPC_CLT_TEST,
    IPC_EP_MRPC_CMN_SRV,
    IPC_EP_MRPC_CMN_CLT,
    IPC_EP_MRPC_BUS_CLT,
    IPC_EP_MRPC_BUS_SRV,
    IPC_EP_MAX,
};

enum
{
    IPC_MSG_RELEASE,
    IPC_MSG_HOLD,
};

struct vring_desc
{
    uint32_t addr;
    uint16_t len;
    uint16_t flags;
};

struct vring_ready
{
    uint16_t desc_idx;
};

struct vring_avail
{
    uint16_t desc_idx;
};

struct vring_hdr
{
    uint32_t status;
    uint16_t ready_wr_idx;
    uint16_t avail_wr_idx;
    struct vring_desc  *desc;
    struct vring_avail *avail;
    struct vring_ready *ready;
};

union ipc_eid
{
    uint16_t val;
    struct
    {
        uint8_t chan;
        /*
         * Endpoint index and owning core, packed - see IPC_EID_* above.
         * Named ep_core rather than ep so that code reaching for a bare
         * endpoint index fails to compile instead of silently reading the
         * core bits along with it. Use IPC_EID_EP() / IPC_EID_CORE().
         */
        uint8_t ep_core;
    } id;
};

_Static_assert(IPC_EP_MAX <= IPC_EID_EP_MASK,
               "IPC_EP_MAX no longer fits in the eid endpoint field");
_Static_assert(IPC_CHAN_MAX <= 0xFF,
               "IPC_CHAN_MAX no longer fits in the eid channel byte");

struct ipc_epmsg_hdr
{
    union ipc_eid dst_id;
    union ipc_eid src_id;
#ifdef IPC_MSG_SEGMENT
    void *next;
#endif
    uint16_t desc_idx;
    uint16_t len;
};

struct ipc_epmsg
{
    struct ipc_epmsg_hdr hdr;
    uint8_t data[];
};

struct ipc_msg_hdr
{
    uint16_t id;
    uint16_t len;
    uint32_t data[];
};

struct ipc_msg_desc_hdr
{
    union ipc_eid dst_id;
    union ipc_eid src_id;
    uint16_t flags;
    uint16_t seq;
    uint16_t data_len;
#ifdef IPC_MSG_SEGMENT
    uint32_t total_len;
#endif
};

struct ipc_msg_desc
{
    struct ipc_msg_desc_hdr hdr;
    void *data;
#ifdef IPC_MSG_SEGMENT
    void *seg[IPC_MSG_SEGMENT_MAX - 1];
#endif
};

struct ipc_signal
{
    uint32_t state;
};

struct ipc_ep;
typedef int32_t (*ipc_ep_handler_t)(struct ipc_msg_desc *msg, void *arg);

#define EPMSG_FROM_BUF(buf)                      ((struct ipc_epmsg *)((char *)(buf) - offsetof(struct ipc_epmsg, data)))
#define IPC_GET_EPMSG_LEN(buf)                   (IPC_EPMSG_GET_LEN(EPMSG_FROM_BUF(buf)))

#endif
