/**
 ****************************************************************************************
 *
 * Copyright (C) ListenAI 2024
 *
 *
 ****************************************************************************************
*/

#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include <rtos_al.h>
#include "core_feature_base.h"
#include "ipc_shared.h"
#include "ipc_mem.h"
#include "ipc_queue.h"


extern struct ipc_shared_env_tag ipc_shared_env;


struct ipc_rx_queue_desc
{
    volatile struct vring_hdr *ring;
    volatile void *items;
    uint16_t item_size;
    uint16_t item_cnt;
};

static const struct ipc_rx_queue_desc ipc_rx_queues[IPC_CORE_NUM] =
{
    {
        &ipc_shared_env.hart0_rx_msg_buf.ring,
        ipc_shared_env.hart0_rx_msg_buf.items,
        sizeof(struct ipc_epmsg_hart0_rx),
        IPC_HART0_RX_MSG_BUF_CNT,
    },
    {
        &ipc_shared_env.hart1_rx_msg_buf.ring,
        ipc_shared_env.hart1_rx_msg_buf.items,
        sizeof(struct ipc_epmsg_hart1_rx),
        IPC_HART1_RX_MSG_BUF_CNT,
    },
};

volatile struct vring_hdr *ipc_shared_rx_queue(uint32_t hart)
{
    if (hart >= IPC_CORE_NUM)
        return NULL;

    return ipc_rx_queues[hart].ring;
}

/*
 * Initialize the shared region.
 *
 * Takes no region argument: ipc_rx_queues[] above points at the one shared
 * region this build has, so a second region could not be initialized here
 * anyway. When the region becomes per-link, this grows a link argument and
 * the table is indexed by it.
 */
static int32_t ipc_mem_init_region(void)
{
    struct ipc_shared_env_tag *mem = &ipc_shared_env;
    uint32_t i;

    memset(mem, 0, sizeof(struct ipc_shared_env_tag));

    for (i = 0; i < IPC_CORE_NUM; i++)
    {
        ipc_queue_ring_init(ipc_rx_queues[i].ring, ipc_rx_queues[i].items,
                            ipc_rx_queues[i].item_size, ipc_rx_queues[i].item_cnt);
    }
#if defined(CFG_AMP_IPC_WIFI_HOST) || defined(CFG_AMP_IPC_WIFI_MAC)
    ipc_queue_ring_init(&mem->wifi.txdesc.ring, mem->wifi.txdesc.items, sizeof(struct ipc_wifi_epmsg_txdesc), IPC_WIFI_TXDESC_CNT);
    ipc_queue_ring_init(&mem->wifi.txcfm.ring, mem->wifi.txcfm.items, sizeof(struct ipc_wifi_epmsg_txcfm), IPC_WIFI_TXCFM_CNT);
    ipc_queue_ring_init(&mem->wifi.rxdesc.ring, mem->wifi.rxdesc.items, sizeof(struct ipc_wifi_epmsg_rxdesc), IPC_WIFI_RXDESC_CNT);
    ipc_queue_ring_init(&mem->wifi.rxcfm.ring, mem->wifi.rxcfm.items, sizeof(struct ipc_wifi_epmsg_rxcfm), IPC_WIFI_RXCFM_CNT);
#endif
#ifdef CFG_AMP_IPC_BT_CHAN
    ipc_queue_ring_init(&mem->bt.h2c.ring, mem->bt.h2c.items, sizeof(struct bt_ipc_epmsg), IPC_BT_H2C_CNT);
    ipc_queue_ring_init(&mem->bt.c2h.ring, mem->bt.c2h.items, sizeof(struct bt_ipc_epmsg), IPC_BT_C2H_CNT);
#endif

    /* Publish the patterns last so the peer never accepts a partial layout. */
    mem->hdr.config_addr = (uint32_t)mem->config;
    mem->hdr.config_len  = sizeof(mem->config);
    mem->state = IPC_INIT;
    __RWMB();
    mem->hdr.pattern1 = IPC_PATTERN1;
    mem->hdr.pattern2 = IPC_PATTERN2;
    __RWMB();

    return 0;
}

static bool ipc_mem_region_owner;

void ipc_mem_init(void)
{
    ipc_mem_init_region();
    ipc_mem_region_owner = true;
}

bool ipc_mem_is_owner(void)
{
    return ipc_mem_region_owner;
}

int32_t ipc_shared_layout_check(void)
{
    if (ipc_shared_env.hdr.pattern1 != IPC_PATTERN1 ||
        ipc_shared_env.hdr.pattern2 != IPC_PATTERN2)
        return -1;

    __RWMB();
    if (ipc_shared_env.hdr.config_addr != (uint32_t)ipc_shared_env.config ||
        ipc_shared_env.hdr.config_len  != sizeof(ipc_shared_env.config))
        return -1;

    return 0;
}
