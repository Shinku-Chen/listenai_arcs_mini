/**
 ****************************************************************************************
 *
 * @file ipc_shared.h
 *
 *
 * Copyright (C) ListenAI 2024
 *
 ****************************************************************************************
 */
#ifndef _IPC_SHARED_H_
#define _IPC_SHARED_H_

#include <stdbool.h>
#include "ipc_types.h"
#include "amp_shared.h"

#if defined(CFG_AMP_IPC_WIFI_HOST) || defined(CFG_AMP_IPC_WIFI_MAC)
#include "ipc_wifi_shared.h"
#endif
#ifdef CFG_AMP_IPC_BT_CHAN
#include "ipc_bt_shared.h"
#endif


#ifndef IPC_CORE_NUM
#define IPC_CORE_NUM                       2
#endif

#ifndef IPC_HART0_RX_MSG_BUF_SIZE
#define IPC_HART0_RX_MSG_BUF_SIZE          96
#endif
#ifndef IPC_HART1_RX_MSG_BUF_SIZE
#define IPC_HART1_RX_MSG_BUF_SIZE         64
#endif

#ifndef IPC_HART0_RX_MSG_BUF_CNT
#define IPC_HART0_RX_MSG_BUF_CNT           16
#endif
#ifndef IPC_HART1_RX_MSG_BUF_CNT
#define IPC_HART1_RX_MSG_BUF_CNT          16
#endif


/*
 * This core view of the two queues. Derived from the physical core, so nothing
 * on the message path needs to know which core owns the link.
 */
#if defined(BOOT_HARTID) && (BOOT_HARTID == 1)
#define IPC_LOCAL_RX_MSG_BUF_SIZE          IPC_HART1_RX_MSG_BUF_SIZE
#define IPC_REMOTE_RX_MSG_BUF_SIZE         IPC_HART0_RX_MSG_BUF_SIZE
#else
#define IPC_LOCAL_RX_MSG_BUF_SIZE          IPC_HART0_RX_MSG_BUF_SIZE
#define IPC_REMOTE_RX_MSG_BUF_SIZE         IPC_HART1_RX_MSG_BUF_SIZE
#endif



/*"Please do not modify it; its value is determined by the layout of IPC RAM in the .ld file.
 * Otherwise, you need to recompile the firmware."*/
#define IPC_SHARED_HDR_ADDR             0x20050000
#define IPC_PATTERN1                    0x4950435F
#define IPC_PATTERN2                    0x69736F6B


#define IPC_INIT                        0x00000000    /*INIT*/
#define IPC_READY                       0x52454459    /*REDY*/
#define IPC_CFG_SIZE                    128

struct ipc_hart0_rx_buf
{
    uint32_t data[IPC_HART0_RX_MSG_BUF_SIZE / 4]; ///< Message data
};

struct ipc_epmsg_hart0_rx
{
    struct ipc_epmsg ephdr;
    struct ipc_hart0_rx_buf buf;
};

struct ipc_hart1_rx_buf
{
    uint32_t data[IPC_HART1_RX_MSG_BUF_SIZE / 4]; ///< Message data
};

struct ipc_epmsg_hart1_rx
{
    struct ipc_epmsg ephdr;
    struct ipc_hart1_rx_buf buf;
};

struct ipc_hart0_rx_msg_tag
{
    struct vring_hdr   ring;
    struct vring_desc  desc[IPC_HART0_RX_MSG_BUF_CNT];
    struct vring_avail avail[IPC_HART0_RX_MSG_BUF_CNT];
    struct vring_ready ready[IPC_HART0_RX_MSG_BUF_CNT];
    struct ipc_epmsg_hart0_rx items[IPC_HART0_RX_MSG_BUF_CNT];
};

struct ipc_hart1_rx_msg_tag
{
    struct vring_hdr   ring;
    struct vring_desc  desc[IPC_HART1_RX_MSG_BUF_CNT];
    struct vring_avail avail[IPC_HART1_RX_MSG_BUF_CNT];
    struct vring_ready ready[IPC_HART1_RX_MSG_BUF_CNT];
    struct ipc_epmsg_hart1_rx items[IPC_HART1_RX_MSG_BUF_CNT];
};

struct __attribute__((aligned(4))) ipc_shared_hdr
{
    /// Pattern for host to check if shared memory is initialized
    volatile uint32_t pattern1;
    volatile uint32_t pattern2;
    volatile uint32_t config_addr; /*The address of 'config'*/
    volatile uint32_t config_len;  /*The length of 'config'*/
};

struct ipc_dbg_tag
{
    volatile uint32_t pattern;
    volatile uint32_t status;
    volatile uint32_t buffer_start;
    volatile uint32_t buffer_size;
    volatile uint32_t write_pos;
    volatile uint32_t read_pos;
};

/// Structure describing the IPC data shared with the host CPU
struct __attribute__((aligned(4))) ipc_shared_env_tag
{
    volatile struct ipc_shared_hdr hdr;
    volatile uint32_t state;
    volatile struct ipc_signal hart_signal[IPC_CORE_NUM];

    volatile struct ipc_hart0_rx_msg_tag hart0_rx_msg_buf;
    volatile struct ipc_hart1_rx_msg_tag hart1_rx_msg_buf;

#if defined(CFG_AMP_IPC_WIFI_HOST) || defined(CFG_AMP_IPC_WIFI_MAC)
    volatile struct ipc_wifi_shared_env wifi;
#endif
#ifdef CFG_AMP_IPC_BT_CHAN
    volatile struct ipc_bt_shared_env bt;
#endif
    volatile uint32_t config[IPC_CFG_SIZE / 4];
    volatile struct ipc_dbg_tag dbg_buffer;
    volatile struct amp_shared_info amp_shared;
};


#define __SHAREDRAM_AMP_IPC_ENV __attribute__ ((section("SHAREDRAM_AMP_IPC_ENV")));

/*
 * Receive queue of one hart, by hart id. Returns NULL for an unknown hart.
 * This is the only way core code should reach a receive ring; nothing above
 * ipc_mem.c should mention hart0_rx_msg_buf / hart1_rx_msg_buf.
 */
volatile struct vring_hdr *ipc_shared_rx_queue(uint32_t hart);

void ipc_mem_init(void);

int32_t ipc_shared_layout_check(void);

#endif
