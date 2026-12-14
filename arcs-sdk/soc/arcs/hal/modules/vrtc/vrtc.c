/****************************************************************************************
 *
 * @file vrtc.c
 *
 *
 * Copyright (C) ListenAI 2023
 *
 * Created on: Jan 11, 2024
 *
 *
 ****************************************************************************************
 */
#include <stdio.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include "Driver_AON_TIMER.h"
#include "ClockManager.h"
#include "arcs_ap.h"
#include "rtos_al.h"
#include "vrtc.h"
#include "amp_shared.h"
#ifdef CFG_AMP_IPC
#include "ipc.h"
#include "ipc_utils.h"
#include "ic_spinlock.h"
#endif
#include "PowerManager.h"
#include "pm.h"
#include "log_print.h"

#define VRTC_TIMER_VALUE_MASK          (0xFFFFFF)
#define VRTC_TIMEOUT                   (20) /*s*/
#define VRTC_CALI_PERIOD               2//(VRTC_TIMEOUT - 2) /*s*/
#define VRTC_DEFAULT_VAL               (VRTC_TIMEOUT * 32768)
#define VRTC_FREQ_SHIFT                10
#define VRTC_CLOCK_DRIFT               0 /*drfit(us) per second*/

#define VRTC_MIN_SLEEP_TICK           (2000/32)

#define VRTC_COALESCE_US              100


#define VRTC_PERIOD_MIN_US            100

#define VRTC_REG_TICK_MAX             0xFFFFFF

#define VRTC_TICK_1S                  (100000/32)

#ifndef CFG_AMP_IPC

#define VRTC_SPIN_LOCK(lock)
#define VRTC_SPIN_UNLOCK(lock)
#define VRTC_SPIN_LOCK_IRQSAVE(lock)             GLOBAL_INT_DISABLE();
#define VRTC_SPIN_UNLOCK_IRQSAVE(lock)           GLOBAL_INT_RESTORE();

#else

#define VRTC_SPIN_LOCK(lock)                     ic_spin_lock(lock)
#define VRTC_SPIN_UNLOCK(lock)                   ic_spin_unlock(lock)
#define VRTC_SPIN_LOCK_IRQSAVE(lock)             ic_spin_lock_irqsave(lock)
#define VRTC_SPIN_UNLOCK_IRQSAVE(lock)           ic_spin_unlock_irqsave(lock)

#endif

#define VRTC_DEBUG  0

#if VRTC_DEBUG
#define vrtc_dbg(fmt, ...)    logDbg(fmt, ##__VA_ARGS__)
#define vrtc_err(fmt, ...)    logDbg(fmt, ##__VA_ARGS__)
#else
#define vrtc_dbg(fmt, ...)
#define vrtc_err(fmt, ...)    logDbg(fmt, ##__VA_ARGS__)
#endif

#define VRTC_START_CALI() do {\
                            IP_AON_CTRL->REG_BT_RC_CALI.bit.RCCAL_START = 0x1;\
                          } while(0)


/*
 * Builds that never touch lisa_pm (no CFG_VRTC/CFG_VRTC_PROXY defined at
 * all) previously fell back to owning the hardware directly; preserve
 * that default now that CFG_VRTC is an explicit role macro.
 */
#ifndef CFG_VRTC
#if defined(CFG_VRTC_PROXY) && CFG_VRTC_PROXY
#define CFG_VRTC 0
#else
#define CFG_VRTC 1
#endif
#endif

/*
 * This file is built for two roles, selected by the project makefile:
 *
 *   CFG_VRTC        This core owns the AON timer.  It keeps the timer pool and
 *                   the ISR, and it also holds the *_PEER slots on behalf of
 *                   the other core, answering IPC_SIG_VRTC_SET.
 *   CFG_VRTC_PROXY  This core owns no hardware.  Arm requests are posted to the
 *                   owner through the shared vrtc_reg mailbox, and handlers run
 *                   here when the owner rings IPC_SIG_VRTC_ALERT.
 *
 * Everything before the role split is role-neutral (it only reads the shared
 * time base).  The public timer API at the bottom is written once with the
 * role branch inline.
 */
#if defined(CFG_VRTC) || defined(CFG_VRTC_PROXY)

#if CFG_VRTC

struct vrtc_timer
{
    int16_t slot;
    int16_t next;
    uint32_t sec;
    uint32_t usec;
    uint32_t src_bit;
    uint32_t period_us;  /* 0 = one-shot, else re-armed on the deadline grid */
    void (*handler) (int32_t args);
#if VRTC_DEBUG
    uint64_t begin;
    uint64_t scheduled;
    uint64_t end;
#endif
};
#if !defined(CFG_AMP_IPC)
struct vrtc_reg_info reg_info;
#endif
static void *time_handle = NULL;
static struct vrtc_timer vrtc_timer_pool[VRTC_TIMER_SLOT_MAX];
static struct vrtc_timer *vrtc_current_timer = NULL;
static _PM_STARTUP_BSS volatile uint32_t vrtc_flags;
#endif
volatile struct vrtc_reg_info *vrtc_reg;
static bool s_vrtc_initialized;


static void vrtc_update_time(uint32_t value, int32_t compensation)
{
    vrtc_reg->sec  += value / vrtc_reg->freq;
    vrtc_reg->usec += (((value % vrtc_reg->freq) * vrtc_reg->freq_fact) >> VRTC_FREQ_SHIFT) + compensation;

    if (vrtc_reg->usec >= 1000000)
    {
        vrtc_reg->sec  += vrtc_reg->usec / 1000000;
        vrtc_reg->usec %= 1000000;
    }
}

_PM_TEXT_TEXT uint64_t vrtc_get_time_us(void)
{
    uint32_t sec, usec;
    uint64_t time;

    vrtc_get_time(0, &sec, &usec);
    time = ((uint64_t)sec) * 1000000 + usec;

    return time;
}

_PM_TEXT_TEXT int32_t vrtc_get_time(int32_t origin, uint32_t *sec, uint32_t *usec)
{
    uint32_t val, sec_val, usec_val;
#if VRTC_DEBUG
    uint32_t raw, wrap = 0;
#endif
    (void)origin;
    VRTC_SPIN_LOCK_IRQSAVE(IC_SPIN_LOCK_TYPE_VRTC);
    val = IP_AON_TIMER->REG_OSTIMER_CURVAL.all;
#if VRTC_DEBUG
    raw = val;
#endif

    if (!(IP_AON_TIMER->REG_OS_TIMER_IRQ_CAUSE.bit.OSTIMER_STATUS))
    {
        val = vrtc_reg->period - val;
    }
    else
    {
        val = vrtc_reg->period + (vrtc_reg->period - IP_AON_TIMER->REG_OSTIMER_CURVAL.all);
        #if VRTC_DEBUG
        wrap = 1;
        #endif
    }

    sec_val  = vrtc_reg->sec + val / vrtc_reg->freq;
    usec_val = vrtc_reg->usec + (((val % vrtc_reg->freq) * vrtc_reg->freq_fact) >> VRTC_FREQ_SHIFT) + (VRTC_CLOCK_DRIFT * val / vrtc_reg->freq);
    VRTC_SPIN_UNLOCK_IRQSAVE(IC_SPIN_LOCK_TYPE_VRTC);

    if (usec_val >= 1000000)
    {
        sec_val  += usec_val / 1000000;
        usec_val %= 1000000;
    }
    *sec  = sec_val;
    *usec = usec_val;
#if VRTC_DEBUG
    vrtc_dbg("Get wrap %d val %d(%d) time %d.%06d period %d f %d\n", wrap, val, raw, sec_val, usec_val, vrtc_reg->period, vrtc_reg->freq);
#endif
    return 0;
}

uint32_t vrtc_get_freq(void)
{
    return vrtc_reg->freq;
}

/*
 * RC32K ticks -> us at the current calibration.  freq_fact is refreshed along
 * with freq on every RC calibration, so the divide is paid once there and this
 * is only a multiply - cheap enough for a per-sleep path.
 */
uint32_t vrtc_tick_to_us(uint32_t tick)
{
    return (uint32_t)(((uint64_t)tick * vrtc_reg->freq_fact) >> VRTC_FREQ_SHIFT);
}

/*=== CFG_VRTC: hardware owner - timer pool, ISR, and the peer's slots ========*/
#if CFG_VRTC
int32_t vrtc_is_allow_sleep(uint16_t auto_mode)
{
    if (IRQ_enabled(IRQ_RCCAL_DONE_VECTOR) && (vrtc_flags & VRTC_FLAGS_WAITING_RCCALI_DONE))
    {
        return 0;
    }

    if (auto_mode)
    {
        uint32_t val = IP_AON_TIMER->REG_OSTIMER_CURVAL.all;

        if ((val < VRTC_MIN_SLEEP_TICK) || (IP_AON_TIMER->REG_OS_TIMER_IRQ_CAUSE.bit.OSTIMER_STATUS))
            return 0;
    }

    return 1;
}

void vrtc_set_flag(uint32_t flag_bit)
{
    vrtc_flags |= flag_bit;
}

static void vrtc_rccali_done(uint32_t result, uint8_t length)
{
    uint32_t freq;

    freq = (IC_BOARD_XTAL_FREQ << length) / result;
    vrtc_reg->freq = (vrtc_reg->freq + freq) >> 1;
    vrtc_reg->freq_fact = (1000000 << VRTC_FREQ_SHIFT) / vrtc_reg->freq;
    freq = (IC_BOARD_XTAL_FREQ / 1000000);
    IP_AON_CTRL->REG_AON_WF_CTRL2.bit.CFG_SW_RCCAL_VALUE_US = (result << (20 - length)) / freq;
    vrtc_flags &= ~VRTC_FLAGS_WAITING_RCCALI_DONE;
}

/* The free-running time base is not itself a reason to wake the chip.
 * Called with the VRTC lock held; pending peer arms must not lose their
 * wake enable while the IPC doorbell is waiting to be serviced. */
static void vrtc_sync_wakeup_enable_locked(void)
{
#if defined(CONFIG_PM) && (CONFIG_PM)
    bool needed = false;
    uint32_t pending = vrtc_reg->req_pending;

    for (struct vrtc_timer *p = vrtc_current_timer; p != NULL;
         p = p->next == -1 ? NULL : &vrtc_timer_pool[p->next])
    {
        if (!(pending & (1U << p->slot)) || vrtc_reg->req_us[p->slot] != 0)
        {
            needed = true;
            break;
        }
    }
    for (int32_t slot = 0; !needed && slot < VRTC_TIMER_SLOT_MAX; slot++)
        needed = (pending & (1U << slot)) && vrtc_reg->req_us[slot] != 0;

    if (needed)
        IP_AON_CTRL->REG_WAKEUP_ENABLE.all |= 1U << PMU_WAKEUP_TIMER;
    else
        IP_AON_CTRL->REG_WAKEUP_ENABLE.all &= ~(1U << PMU_WAKEUP_TIMER);
#endif
}

static void vrtc_list_remove(int32_t slot)
{
    if (vrtc_current_timer == NULL)
        return;

    if (vrtc_current_timer->slot == slot)
    {
        vrtc_current_timer = (vrtc_current_timer->next == -1)
                              ? NULL : &vrtc_timer_pool[vrtc_current_timer->next];
        return;
    }

    for (struct vrtc_timer *p = vrtc_current_timer; p->next != -1; p = &vrtc_timer_pool[p->next])
    {
        if (p->next == slot)
        {
            p->next = vrtc_timer_pool[slot].next;
            return;
        }
    }
}

static bool vrtc_list_insert(int32_t slot)
{
    struct vrtc_timer *node = &vrtc_timer_pool[slot];

    if ((vrtc_current_timer == NULL) ||
        (node->sec < vrtc_current_timer->sec) ||
        ((node->sec == vrtc_current_timer->sec) && (node->usec < vrtc_current_timer->usec)))
    {
        node->next = vrtc_current_timer ? vrtc_current_timer->slot : -1;
        vrtc_current_timer = node;
        return true;
    }

    struct vrtc_timer *p = vrtc_current_timer;
    while (p->next != -1)
    {
        struct vrtc_timer *n = &vrtc_timer_pool[p->next];
        if ((node->sec < n->sec) || ((node->sec == n->sec) && (node->usec < n->usec)))
            break;
        p = n;
    }
    node->next = p->next;
    p->next    = slot;

    return false;
}

static void vrtc_checkpoint_live(void)
{
    uint32_t tick = IP_AON_TIMER->REG_OSTIMER_CURVAL.all;

    if (!(IP_AON_TIMER->REG_OS_TIMER_IRQ_CAUSE.bit.OSTIMER_STATUS))
    {
        vrtc_update_time(vrtc_reg->period - tick, (VRTC_CLOCK_DRIFT * vrtc_reg->period / vrtc_reg->freq));
    }
    else
    {
        IP_AON_TIMER->REG_OS_TIMER_IRQ_CLR.all = 0x1;
        vrtc_update_time(vrtc_reg->period + (vrtc_reg->period - IP_AON_TIMER->REG_OSTIMER_CURVAL.all),
                          (VRTC_CLOCK_DRIFT * (vrtc_reg->period - tick) / vrtc_reg->freq));
    }
}

static void vrtc_program_next(void)
{
    uint64_t now_us, dead_us;
    uint32_t ticks;

    if (vrtc_current_timer == NULL)
    {
        /* Retire an old expiry before publishing the new 20-second period. */
        IP_AON_TIMER->REG_OS_TIMER_IRQ_CLR.all = 0x1;
        AON_TIMER_SetTimerPeriodByCount(time_handle, VRTC_DEFAULT_VAL);
        vrtc_reg->period = VRTC_DEFAULT_VAL;
        return;
    }

    now_us  = (uint64_t)vrtc_reg->sec * 1000000 + vrtc_reg->usec;
    dead_us = (uint64_t)vrtc_current_timer->sec * 1000000 + vrtc_current_timer->usec;

    if (dead_us <= now_us)
    {
        ticks = 1;
    }
    else
    {
        ticks = (uint32_t)(((dead_us - now_us) * vrtc_reg->freq) / 1000000);
        if (ticks == 0)
            ticks = 1;
        if (ticks > VRTC_REG_TICK_MAX)
        {
            vrtc_err("Invalid vrtc tick: %u\n", ticks);
            ticks = VRTC_TICK_1S;
        }
    }

    /* An expiry between checkpoint and reload belongs to the old period.
     * Clear it before reload so the ISR cannot advance by the new period.
     * Reload waits for CURVAL and synchronizes the asynchronous IRQ clear. */
    IP_AON_TIMER->REG_OS_TIMER_IRQ_CLR.all = 0x1;
    AON_TIMER_SetTimerPeriodByCount(time_handle, ticks - 1);
    vrtc_reg->period = ticks;
#if VRTC_DEBUG
    vrtc_current_timer->scheduled = rtos_get_sys_us();
    vrtc_dbg("Active: slot %d tick %d sch %d rtc %d.%06d\n", vrtc_current_timer->slot, ticks, (uint32_t)vrtc_current_timer->scheduled, vrtc_reg->sec, vrtc_reg->usec);
#endif
}

static int32_t vrtc_collect_expired(void (*fired[])(int32_t args), int32_t max,
                                    bool force_head, uint32_t *src_bits)
{
    int32_t nfired = 0;
    uint32_t src = 0;

    while (vrtc_current_timer != NULL)
    {
        uint64_t now_us  = (uint64_t)vrtc_reg->sec * 1000000 + vrtc_reg->usec;
        uint64_t head_us = (uint64_t)vrtc_current_timer->sec * 1000000 + vrtc_current_timer->usec;

        if (!force_head && (head_us > now_us) && ((head_us - now_us) > VRTC_COALESCE_US))
            break;

        force_head = false;
        src |= vrtc_current_timer->src_bit;

        if (nfired < max)
            fired[nfired++] = vrtc_current_timer->handler;

        if (vrtc_current_timer->period_us)
        {
            int32_t  slot     = vrtc_current_timer->slot;
            uint32_t period   = vrtc_timer_pool[slot].period_us;
            uint64_t floor_us = now_us + VRTC_COALESCE_US;

            /*
             * Advance by whole periods until the next deadline clears the
             * coalesce window - in one step, because the time base can jump by
             * a whole sleep at once on the wake path and a loop would then
             * iterate once per missed period, inside an ISR.  Always at least
             * one period, so a forced head that is not due yet still moves on.
             */
            head_us += (head_us <= floor_us)
                       ? (((floor_us - head_us) / period) + 1) * period
                       : period;

            vrtc_list_remove(slot);
            vrtc_timer_pool[slot].sec  = (uint32_t)(head_us / 1000000);
            vrtc_timer_pool[slot].usec = (uint32_t)(head_us % 1000000);
            vrtc_list_insert(slot);
        }
        else
        {
            vrtc_list_remove(vrtc_current_timer->slot);
        }
    }

    vrtc_program_next();
    vrtc_sync_wakeup_enable_locked();

    if (src_bits)
        *src_bits = src;

    return nfired;
}

static void vrtc_isr(uint32_t event, void* workspace)
{
    void (*fired[VRTC_TIMER_SLOT_MAX])(int32_t args);
    int32_t nfired = 0;
#if VRTC_DEBUG
    if (vrtc_current_timer)
    {
        vrtc_current_timer->end = rtos_get_sys_us();
        vrtc_dbg("\nISR: slot %d period %u rtc %d.%06d mtime %u-%u=%u sched %u\n",
            vrtc_current_timer->slot, vrtc_reg->period, vrtc_reg->sec, vrtc_reg->usec,  (uint32_t)vrtc_current_timer->begin, (uint32_t)vrtc_current_timer->end,
            (uint32_t)(vrtc_current_timer->end - vrtc_current_timer->begin), (uint32_t)vrtc_current_timer->scheduled);
    }
#endif
    //VRTC_START_CALI();
    VRTC_SPIN_LOCK(IC_SPIN_LOCK_TYPE_VRTC);
    vrtc_update_time(vrtc_reg->period, (VRTC_CLOCK_DRIFT * vrtc_reg->period / vrtc_reg->freq));

    nfired = vrtc_collect_expired(fired, (int32_t)(sizeof(fired) / sizeof(fired[0])), false, NULL);
    VRTC_SPIN_UNLOCK(IC_SPIN_LOCK_TYPE_VRTC);

    for (int32_t i = 0; i < nfired; i++)
    {
        if (fired[i])
            fired[i](0);
    }
}

static void vrtc_schedule_locked(int32_t slot, uint32_t sec, uint32_t usec,
                                 void (*handler) (int32_t args), uint32_t src_bit,
                                 uint32_t period_us)
{
    struct vrtc_timer *next_timer = &vrtc_timer_pool[slot];

    next_timer->sec     = sec;
    next_timer->usec    = usec;
    next_timer->handler = handler;
    next_timer->period_us = period_us;
    next_timer->src_bit = src_bit ? src_bit : (1U << PMU_WAKEUP_TIMER);

    vrtc_list_remove(slot);
    if (vrtc_list_insert(slot))
    {
        vrtc_checkpoint_live();
        vrtc_program_next();
    }
    vrtc_sync_wakeup_enable_locked();
}

static int32_t vrtc_timer_start(int32_t slot, uint32_t delay_us,
                              void (*handler) (int32_t args), uint32_t period_us)
{
    uint32_t tick = 0, sec, usec;

    if ((slot < 0) || (slot >= VRTC_TIMER_SLOT_MAX))
        return -1;

    if (delay_us <= VRTC_PERIOD_MIN_US)
    {
        /*
         * Too close to arm.  A one-shot just runs here; a periodic slot must
         * not, or it would tick once and go silent while reporting success.
         */
        if (period_us)
            return -1;

        if (handler)
            handler(0);

        return 0;
    }

        VRTC_SPIN_LOCK_IRQSAVE(IC_SPIN_LOCK_TYPE_VRTC);
        tick = IP_AON_TIMER->REG_OSTIMER_CURVAL.all;
        if (!(IP_AON_TIMER->REG_OS_TIMER_IRQ_CAUSE.bit.OSTIMER_STATUS))
        {
            tick = vrtc_reg->period - tick;
        }
        else
        {
            tick = vrtc_reg->period + (vrtc_reg->period - IP_AON_TIMER->REG_OSTIMER_CURVAL.all);
        }
    sec  = vrtc_reg->sec + tick / vrtc_reg->freq + delay_us / 1000000;
    usec = vrtc_reg->usec + (((tick % vrtc_reg->freq) * vrtc_reg->freq_fact) >> VRTC_FREQ_SHIFT) + (VRTC_CLOCK_DRIFT * tick / vrtc_reg->freq) + delay_us % 1000000;

        if (usec >= 1000000)
        {
            sec  += usec / 1000000;
            usec %= 1000000;
        }

    vrtc_schedule_locked(slot, sec, usec, handler, (1U << PMU_WAKEUP_TIMER), period_us);
        VRTC_SPIN_UNLOCK_IRQSAVE(IC_SPIN_LOCK_TYPE_VRTC);

    return 0;
}

/* Arm a slot at an absolute vrtc timestamp, one-shot, under a given PMU bit. */
static int32_t vrtc_timer_start_at(int32_t slot, uint64_t deadline_us,
                                       void (*handler) (int32_t args), uint32_t src_bit)
{
    if ((slot < 0) || (slot >= VRTC_TIMER_SLOT_MAX))
        return -1;

    VRTC_SPIN_LOCK_IRQSAVE(IC_SPIN_LOCK_TYPE_VRTC);
    vrtc_schedule_locked(slot, (uint32_t)(deadline_us / 1000000), (uint32_t)(deadline_us % 1000000),
                         handler, src_bit, 0);
    VRTC_SPIN_UNLOCK_IRQSAVE(IC_SPIN_LOCK_TYPE_VRTC);

    return 0;
}

static int32_t vrtc_timer_stop(int32_t slot)
{
    if ((slot < 0) || (slot >= VRTC_TIMER_SLOT_MAX))
        return -1;

    VRTC_SPIN_LOCK_IRQSAVE(IC_SPIN_LOCK_TYPE_VRTC);
    if (vrtc_current_timer == &vrtc_timer_pool[slot])
    {
        vrtc_list_remove(slot);
        vrtc_checkpoint_live();
        vrtc_program_next();
    }
    else
    {
        vrtc_list_remove(slot);
    }
    vrtc_timer_pool[slot].handler   = NULL;
    vrtc_timer_pool[slot].period_us = 0;
    vrtc_sync_wakeup_enable_locked();
    VRTC_SPIN_UNLOCK_IRQSAVE(IC_SPIN_LOCK_TYPE_VRTC);

    return 0;
}

#if defined(CONFIG_PM) && (CONFIG_PM)
_PM_TEXT_TEXT static int32_t vrtc_sleep_wakeup(struct pm_wake_func_args *args)
{
    void (*fired[VRTC_TIMER_SLOT_MAX])(int32_t args);
    int32_t nfired;
    uint32_t src = 0;

    if (!(args->wakeup_cause & (1 << PMU_WAKEUP_TIMER)))
        return 0;

    VRTC_SPIN_LOCK_IRQSAVE(IC_SPIN_LOCK_TYPE_VRTC);
    vrtc_checkpoint_live();

    nfired = vrtc_collect_expired(fired, (int32_t)(sizeof(fired) / sizeof(fired[0])), true, &src);
    vrtc_reg->wakeup_src |= src;
    VRTC_SPIN_UNLOCK_IRQSAVE(IC_SPIN_LOCK_TYPE_VRTC);

    for (int32_t i = 0; i < nfired; i++)
    {
        if (fired[i])
        {
            fired[i](1);
            vrtc_dbg("Wakeup: handler %p\n", fired[i]);
        }
    }

    return 0;
}
#endif
#if defined(CFG_AMP_IPC)
static void vrtc_peer_alert(uint32_t slot_bit, int32_t from_sleep)
{
    VRTC_SPIN_LOCK(IC_SPIN_LOCK_TYPE_VRTC);
    vrtc_reg->alert_pending |= slot_bit;
    VRTC_SPIN_UNLOCK(IC_SPIN_LOCK_TYPE_VRTC);

    amp_app_status_set(AMP_APP_STATUS_VRTC_ALERT);

    if (!from_sleep)
    ipc_send_signal(IPC_SIG_VRTC_ALERT);
}

static void vrtc_peer_sleep_cb(int32_t args)
{
    vrtc_peer_alert(1U << VRTC_TIMER_SLOT_SLEEP_PEER, args);
    vrtc_dbg("%s %d\n", __func__, args);
}

/* VRTC_TIMER_SLOT_PERIOD_PEER expired: tell the core that asked for it. */
static void vrtc_peer_period_cb(int32_t args)
{
    vrtc_peer_alert(1U << VRTC_TIMER_SLOT_PERIOD_PEER, args);
    vrtc_dbg("%s %d\n", __func__, args);
}

/*
 * IPC_SIG_VRTC_SET: drain every slot the peer has posted.  The signal bit is
 * just a doorbell, so two requests posted before we run collapse into one pass
 * over the latest values - which is also what makes re-arming at an unchanged
 * period restart it.
 */
int32_t vrtc_handle_ipc_req(void)
{
    uint32_t pending;

    VRTC_SPIN_LOCK_IRQSAVE(IC_SPIN_LOCK_TYPE_VRTC);
    pending = vrtc_reg->req_pending;
    vrtc_reg->req_pending = 0;
    VRTC_SPIN_UNLOCK_IRQSAVE(IC_SPIN_LOCK_TYPE_VRTC);

    if (pending & (1U << VRTC_TIMER_SLOT_SLEEP_PEER))
    {
        uint32_t delay = vrtc_reg->req_us[VRTC_TIMER_SLOT_SLEEP_PEER];

        if (delay == 0)
            vrtc_timer_stop(VRTC_TIMER_SLOT_SLEEP_PEER);
        else
            vrtc_timer_start(VRTC_TIMER_SLOT_SLEEP_PEER, delay, vrtc_peer_sleep_cb, 0);
    }

    if (pending & (1U << VRTC_TIMER_SLOT_PERIOD_PEER))
    {
        uint32_t period = vrtc_reg->req_us[VRTC_TIMER_SLOT_PERIOD_PEER];

        if (period == 0)
            vrtc_timer_stop(VRTC_TIMER_SLOT_PERIOD_PEER);
        else
            vrtc_timer_start(VRTC_TIMER_SLOT_PERIOD_PEER, period, vrtc_peer_period_cb, period);
    }

    return 0;
}
#endif

int32_t vrtc_set_wakeup_timer(uint64_t deadline_us, void (*handler) (int32_t args), uint32_t src_bit)
{
    return vrtc_timer_start_at(VRTC_TIMER_SLOT_WAKEUP, deadline_us, handler, src_bit);
}

int32_t vrtc_cancel_wakeup_timer(void)
{
    return vrtc_timer_stop(VRTC_TIMER_SLOT_WAKEUP);
}

#else   /* CFG_VRTC_PROXY: no hardware here; every deadline is proxied ==========*/

static void (*vrtc_peer_period_handler) (int32_t args);

/* Post an arm request for a slot the vrtc core holds on our behalf. */
static int32_t vrtc_post_req(int32_t slot, uint32_t req_us)
{
    VRTC_SPIN_LOCK_IRQSAVE(IC_SPIN_LOCK_TYPE_VRTC);
    vrtc_reg->req_us[slot] = req_us;
    vrtc_reg->req_pending |= (1U << slot);
    VRTC_SPIN_UNLOCK_IRQSAVE(IC_SPIN_LOCK_TYPE_VRTC);
    ipc_send_signal(IPC_SIG_VRTC_SET);

    return 0;
}

/* A slot the vrtc core holds for us expired; see vrtc.h for from_sleep. */
void vrtc_handle_ipc_alert(int32_t from_sleep)
{
    uint32_t pending;

    VRTC_SPIN_LOCK_IRQSAVE(IC_SPIN_LOCK_TYPE_VRTC);
    pending = vrtc_reg->alert_pending;
    vrtc_reg->alert_pending = 0;
    VRTC_SPIN_UNLOCK_IRQSAVE(IC_SPIN_LOCK_TYPE_VRTC);

    if (pending == 0)
        return;

    if ((pending & (1U << VRTC_TIMER_SLOT_PERIOD_PEER)) && vrtc_peer_period_handler)
        vrtc_peer_period_handler(from_sleep);
}

#endif  /* role split ends =====================================================*/


int32_t vrtc_set_sleep_timer(uint32_t delay_us, void (*handler) (int32_t args))
{
    if ((vrtc_reg == NULL) || (delay_us <= VRTC_PERIOD_MIN_US))
        return -1;

#if CFG_VRTC
    return vrtc_timer_start(VRTC_TIMER_SLOT_SLEEP, delay_us, handler, 0);
#else
    (void)handler;
    return vrtc_post_req(VRTC_TIMER_SLOT_SLEEP_PEER, delay_us);
#endif
}

int32_t vrtc_cancel_sleep_timer(void)
{
    if (vrtc_reg == NULL)
        return -1;
#if CFG_VRTC
    return vrtc_timer_stop(VRTC_TIMER_SLOT_SLEEP);
#else
    return vrtc_post_req(VRTC_TIMER_SLOT_SLEEP_PEER, 0);
#endif
}

int32_t vrtc_set_period_timer(uint32_t period_us, void (*handler) (int32_t args))
{
    if (vrtc_reg == NULL)
        return -1;
    if (period_us == 0)
        return vrtc_cancel_period_timer();
    /*
     * Checked here rather than only where the slot is armed, so a proxy core
     * rejects it locally instead of posting a request the owner will drop.
     */
    if (period_us <= VRTC_PERIOD_MIN_US)
        return -1;
#if CFG_VRTC
    return vrtc_timer_start(VRTC_TIMER_SLOT_PERIOD, period_us, handler, period_us);
#else
    vrtc_peer_period_handler = handler;
    return vrtc_post_req(VRTC_TIMER_SLOT_PERIOD_PEER, period_us);
#endif
}

int32_t vrtc_cancel_period_timer(void)
{
    if (vrtc_reg == NULL)
        return -1;
#if CFG_VRTC
    return vrtc_timer_stop(VRTC_TIMER_SLOT_PERIOD);
#else
    vrtc_peer_period_handler = NULL;
    return vrtc_post_req(VRTC_TIMER_SLOT_PERIOD_PEER, 0);
#endif
}

uint32_t vrtc_get_wakeup_src(void)
{
    return vrtc_reg->wakeup_src;
}

void vrtc_clear_wakeup_src(void)
{
    vrtc_reg->wakeup_src = 0;
}

#if defined(CONFIG_PM) && (CONFIG_PM)
static int32_t vrtc_pm_exit(struct pm_exit_func_args *args)
{
#if !CFG_VRTC
    vrtc_handle_ipc_alert((args->wakeup_cause & (1U << PMU_WAKEUP_TIMER)) &&
                         (pm_get_wakeup_source() & (1U << PM_WAKEUP_TIMER)));
#else
    (void)args;
#endif
    /* GPIO/RTC or an aborted entry can leave a tickless one-shot armed. */
    return vrtc_cancel_sleep_timer();
}
#endif

int32_t vrtc_init(void)
{
    if (s_vrtc_initialized)
        return 0;

#if CFG_VRTC
    volatile struct vrtc_timer *timer;
#endif
#if !defined(CFG_AMP_IPC)
    memset(&reg_info, 0, sizeof(struct vrtc_reg_info));
    vrtc_reg = &reg_info;
#else
    vrtc_reg = &(amp_shared_get()->vrtc_reg);
#endif

#if CFG_VRTC
    for (int32_t i = 0; i < VRTC_TIMER_SLOT_MAX; i++)
    {
        timer = &vrtc_timer_pool[i];
        timer->slot    = i;
        timer->next  = -1;
        timer->sec   = 0;
        timer->usec  = 0;
        timer->src_bit = (1U << PMU_WAKEUP_TIMER);
        timer->period_us = 0;
        timer->handler = NULL;
    }

    HAL_CRM_SetRc32kCaliStart();
    vrtc_reg->freq = CRM_GetSrcFreq(CRM_IpSrcAon32kClk);
    vrtc_reg->freq_fact   = (1000000 << VRTC_FREQ_SHIFT) / vrtc_reg->freq;
    vrtc_reg->req_pending   = 0;
    vrtc_reg->alert_pending = 0;
    for (int32_t i = 0; i < VRTC_TIMER_SLOT_MAX; i++)
        vrtc_reg->req_us[i] = 0;
    vrtc_reg->sec    = 0;
    vrtc_reg->usec   = 0;
    vrtc_reg->period = VRTC_DEFAULT_VAL;
    vrtc_flags = 0;

    vrtc_dbg("vrtc_init: freq %d fact %d\n", vrtc_reg->freq, vrtc_reg->freq_fact);

    time_handle = AON_TIMER();
    AON_TIMER_Initialize(time_handle, vrtc_isr, NULL);
    AON_TIMER_PowerControl(time_handle, CSK_POWER_FULL);
    AON_TIMER_Control(time_handle, HAL_AON_TIMER_MODE_Repeat | HAL_AON_TIMER_INTERRUPT_Enabled | HAL_AON_TIMER_CLK_SEL_Rc32k);
    AON_TIMER_SetTimerPeriodByCount(time_handle, VRTC_DEFAULT_VAL);
    AON_TIMER_StartTimer(time_handle);

    IP_AON_CTRL->REG_AON_WF_CTRL2.bit.CFG_SW_RCCAL_VALUE_US = (IP_AON_CTRL->REG_BT_RC_CALI.bit.RCCAL_RESULT << (20 - IP_AON_CTRL->REG_BT_RC_CALI.bit.RCCAL_LENGTH)) / (IC_BOARD_XTAL_FREQ / 1000000);
    IP_AON_CTRL->REG_BT_RC_CALI_IRQ.bit.RCCAL_DONE_CLR = 1;
    HAL_CRM_Rc32kCaliSubscribe(HAL_CRM_RCCALI_CLIENT_VRTC,
                               vrtc_rccali_done);
#endif

#if defined(CONFIG_PM) && (CONFIG_PM)
    int32_t ret;
    pm_handler_ops_t ops = {
    #if CFG_VRTC
        .on_wake = vrtc_sleep_wakeup,
    #endif
        .on_exit = vrtc_pm_exit,
    };

    /*
     * Needs pm_init() to have run first - pm_device_register() rejects the
     * registration outright while the PM env is still down, and a proxy core
     * that silently skips this never drains a parked alert.
     */
    ret = pm_device_register(PM_DEV_ID_TIMER, &ops);
    if (ret != 0)
    {
        vrtc_err("vrtc init failed: %d\n", ret);
        return ret;
    }
#endif

    s_vrtc_initialized = true;
    return 0;
}
#endif
