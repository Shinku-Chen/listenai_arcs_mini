/****************************************************************************************
 *
 * @file vrtc.h
 *
 *
 * Copyright (C) ListenAI 2023
 *
 * Created on: Jan 11, 2024
 *
 *
 ****************************************************************************************
 */

#ifndef __VRTC_H__
#define __VRTC_H__

#define VRTC_FLAGS_WAITING_RCCALI_DONE        0x00000001

/*
 * One AON timer drives every deadline below.  Exactly one core is built with
 * CFG_VRTC and owns that hardware; the other is built with CFG_VRTC_PROXY and
 * owns no slot of its own - it posts requests over IPC and the owner keeps a
 * *_PEER slot on its behalf.  The API is the same on both, so callers never
 * need to know which core they are on.
 *
 * Slots are named for what the deadline is for, and carry _PEER when the owner
 * is holding it for the other core:
 */
enum
{
    VRTC_TIMER_SLOT_SLEEP = 0,     /* tickless sleep deadline, this core  */
    VRTC_TIMER_SLOT_SLEEP_PEER,    /* tickless sleep deadline, peer core  */
    VRTC_TIMER_SLOT_WAKEUP,        /* one-shot wakeup deadline, this core */
    VRTC_TIMER_SLOT_PERIOD,        /* periodic timer, this core           */
    VRTC_TIMER_SLOT_PERIOD_PEER,   /* periodic timer, peer core           */
    VRTC_TIMER_SLOT_MAX,
};

int32_t vrtc_init(void);

uint64_t vrtc_get_time_us(void);
int32_t vrtc_get_time(int32_t origin, uint32_t *sec, uint32_t *usec);
int32_t vrtc_is_allow_sleep(uint16_t auto_mode);
void vrtc_set_flag(uint32_t flag_bit);

/*
 * The three timers differ in when they fire and whether they repeat.  All of
 * them wake the chip from light sleep.
 *
 * Handlers must be short and must not block: most delivery paths are interrupt
 * context - the AON timer ISR, the PM wake path with args != 0, or, on a proxy
 * core, the IPC signal handler.  The one exception is a proxy core draining an
 * alert parked across its own sleep, which runs from the PM exit hook in task
 * context with interrupts on; write handlers to the stricter ISR rule, since
 * the same handler reaches both paths.
 *
 *   sleep  one-shot, delay_us from now.  Bounds one tickless sleep; PM re-arms
 *          it on every sleep entry.
 *   wakeup one-shot, at an absolute deadline, reported under a caller-supplied
 *          PMU wakeup bit.  Used by the radio to wake at a fixed instant.
 *   period repeating every period_us.  The grid is anchored when it is armed
 *          and advanced by whole periods from there, so a handler that runs
 *          late - or an early wake from an unrelated source - never shifts the
 *          phase.  Re-arming re-anchors and replaces the handler.
 */
int32_t vrtc_set_sleep_timer(uint32_t delay_us, void (*handler) (int32_t args));
/* Retire a tickless deadline after an early wake or before manual sleep. */
int32_t vrtc_cancel_sleep_timer(void);

int32_t vrtc_set_wakeup_timer(uint64_t deadline_us, void (*handler) (int32_t args), uint32_t src_bit);
int32_t vrtc_cancel_wakeup_timer(void);

int32_t vrtc_set_period_timer(uint32_t period_us, void (*handler) (int32_t args));
int32_t vrtc_cancel_period_timer(void);

uint32_t vrtc_get_wakeup_src(void);
void vrtc_clear_wakeup_src(void);

/*
 * Cross-core handlers:
 *   req    on the CFG_VRTC core, from the IPC ISR - the peer posted arm
 *          requests, arm its slots.
 *   alert  on the CFG_VRTC_PROXY core - a slot held for us expired.  Called
 *          from the IPC ISR with from_sleep 0, and from vrtc's own PM exit
 *          hook with from_sleep 1 when the timer is what woke this core -
 *          parking the alert is what the owner does instead of ringing while
 *          we are held in the pm_sleep_startup() __WFI(), because it must not
 *          release us before IPC_SIG_WAKEUP.  Nothing dispatches the parked
 *          alert on the IPC side, so the PM exit hook is the only delivery
 *          path for it.  from_sleep is passed straight to the period handler,
 *          so a handler sees the same flag here as it would on the core that
 *          owns the timer.
 *
 * The PM exit hook is registered by vrtc_init() on a proxy core, so vrtc_init()
 * must run *after* pm_init() there - pm_device_register() refuses while the PM
 * env is down, and without the hook a parked alert is never drained.
 */
int32_t vrtc_handle_ipc_req(void);
void vrtc_handle_ipc_alert(int32_t from_sleep);

#endif

