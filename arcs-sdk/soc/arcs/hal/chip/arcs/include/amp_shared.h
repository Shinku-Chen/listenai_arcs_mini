/**
 ****************************************************************************************
 *
 * @file amp_shared.h
 *
 * @brief Shared memory in an AMP system
 *
 * Copyright (C) ListenAI 2025
 *
 ****************************************************************************************
 */
#ifndef _AMP_SHARED_H_
#define _AMP_SHARED_H_

#include <stdint.h>
/* vrtc_reg_info sizes its request array by the vrtc slot count. */
#include "utils/vrtc.h"

#if defined(CONFIG_PM) && (CONFIG_PM == 1)
#include "pm.h"
#endif

/*
 * Halt the other core
 */
#define AMP_APP_STATUS_HALT_PEER_ACK             0x00000001
#define AMP_APP_STATUS_HALT_PEER_RESUME          0x00000002
#define AMP_APP_STATUS_HALT_PEER_RESUME_ACK      0x00000004
#define AMP_APP_STATUS_HALT_PEER_ALL             0x00000007

#define AMP_APP_STATUS_VRTC_ALERT                0x00000008

#if defined(CFG_AMP_IPC)
#define CONFIG_CORE_NUM      2
#else
#define CONFIG_CORE_NUM      1
#endif

struct vrtc_reg_info {
    uint32_t sec;
    uint32_t usec;
    uint32_t freq;
    uint32_t freq_fact;
    uint32_t period;
    uint32_t wakeup_src;
    /*
     * Cross-core timer proxy.  The CFG_VRTC_PROXY core posts an arm request by
     * writing req_us[slot], setting that slot's bit in req_pending and ringing
     * IPC_SIG_VRTC_SET.  The CFG_VRTC core arms the slot and, when it expires,
     * sets the slot's bit in alert_pending and rings IPC_SIG_VRTC_ALERT.
     *
     * req_us[] holds a period for VRTC_TIMER_SLOT_PERIOD_PEER and a one-shot
     * duration otherwise; 0 cancels.  The pending masks are what separates
     * "no request" from "cancel", and say which slot an alert came from.
     *
     * Both the masks and req_us[] are indexed by the slot number itself, so
     * only the *_PEER entries are ever touched and the rest stay zero.  That
     * spends a few words of shared memory to keep one numbering across the
     * mailbox, the timer pool and the IPC handlers - a separate "peer request"
     * numbering would have to be translated at every crossing, and getting
     * that translation wrong arms the wrong slot silently.
     */
    uint32_t req_pending;
    uint32_t alert_pending;
    uint32_t req_us[VRTC_TIMER_SLOT_MAX];
};

#if defined(CONFIG_PM) && (CONFIG_PM == 1)
struct pm_core_context {
    volatile int32_t state;
    volatile uint32_t cross_core_lock;
};
struct pm_shared_data {
    struct pm_core_context core_ctx[CONFIG_CORE_NUM];

    volatile uint32_t last_wakeup_cause;
    /*
     * PM policy packed into one naturally aligned word (see PM_CFG_* in
     * pm_impl.h), so a reader always gets a self-consistent policy from a
     * single load and no locking protocol is needed.  A zero generation
     * field means the PM primary has not published its policy yet.
     */
    volatile uint32_t config;
    pm_sleep_config_t sleep_cfg;
};
#endif
struct amp_shared_info {
    volatile uint32_t app_status;
    volatile struct vrtc_reg_info vrtc_reg;
#if defined(CONFIG_PM) && (CONFIG_PM == 1)
    struct pm_shared_data pm_data;
#endif
};

void amp_shared_bind(volatile struct amp_shared_info *shared);
volatile struct amp_shared_info *amp_shared_get(void);
void amp_app_status_set(uint32_t bit_mask);
uint32_t amp_app_status_get(uint32_t bit_mask);
void amp_app_status_clear(uint32_t bit_mask);
uint32_t amp_app_status_read(void);
void amp_app_status_write(uint32_t status);

#endif
