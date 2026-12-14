/**
 ****************************************************************************************
 *
 * Copyright (C) ListenAI 2023
 *
 *
 ****************************************************************************************
*/
#ifndef _IPC_PLATFORM_H_
#define _IPC_PLATFORM_H_

#include <rtos_def.h>
#include "cache.h"
#include "ipc_types.h"

#define platform_wmb()
#define platform_rmb()

#define IPC_CHAN_INIT(lock)                 rtos_mutex_create(&(lock));
#define IPC_CHAN_DEINIT(lock)               rtos_mutex_delete(lock);
#define IPC_CHAN_LOCK(lock)                 rtos_mutex_lock(lock)
#define IPC_CHAN_UNLOCK(lock)               rtos_mutex_unlock(lock)
#define IPC_PLATFORM_IRQ_OFFSET            16
#define IPC_PLATFORM_IRQ_STATUS(status)    ((status) >> IPC_PLATFORM_IRQ_OFFSET)

/*
 * Number of interrupts the mailbox can raise on one core. Bounds both the
 * IPC_CHAN_IRQ_* values below and ipc_isr_eps[] in ipc_core.c.
 */
#define IPC_IRQ_MAX_NUM                    13

/*
 * Interrupt number per channel, as seen by the core that receives on it.
 *
 * This is a local hardware property, deliberately kept out of the channel id
 * in ipc_types.h: changing an irq here is a rebuild of one core, not a change
 * to the wire protocol. ipc_platform_irq_trigger() maps it to a mailbox bit
 * for the target hart.
 *
 * One irq per channel. Each core owns exactly one end of each channel, so no
 * two local channels can collide; ipc_chan_create() checks anyway.
 *
 * Override any single entry from a project Makefile, e.g.
 *   CFLAGS += -DIPC_CHAN_IRQ_MSG=5
 * Values must be < IPC_IRQ_MAX_NUM.
 */
#ifndef IPC_CHAN_IRQ_MSG
#define IPC_CHAN_IRQ_MSG                   3
#endif
#ifndef IPC_CHAN_IRQ_SIGNAL
#define IPC_CHAN_IRQ_SIGNAL                2
#endif
#ifndef IPC_CHAN_IRQ_WIFI_TX
#define IPC_CHAN_IRQ_WIFI_TX               0
#endif
#ifndef IPC_CHAN_IRQ_WIFI_RX
#define IPC_CHAN_IRQ_WIFI_RX               1
#endif
#ifndef IPC_CHAN_IRQ_BT
#define IPC_CHAN_IRQ_BT                    4
#endif

typedef rtos_mutex  ipc_lock_t;

#ifdef CFG_AMP_IPC_WIFI_HOST

#define IPC_FUNC_ATTR                       __attribute__ ((section (".ramcode")))
#define IPC_FUNC_ALIGN                      __attribute__((aligned(32)))

#else

#define IPC_FUNC_ATTR                       __attribute__((aligned(32)))
#define IPC_FUNC_ALIGN                      __attribute__((aligned(32)))

#endif


void ipc_platform_irq_disable(int32_t chan);
void* ipc_platform_get_task_handle(void);
int32_t ipc_platform_event_wait(uint32_t timeout);
void ipc_platform_init(int8_t (*handle)(uint32_t status, uint32_t param));
int32_t ipc_platform_event_notify(void *ccb, void *arg);
void ipc_platform_irq_trigger(uint32_t hartid, uint32_t irq);

/* Local interrupt number of a logical channel, IPC_IRQ_MAX_NUM if unknown. */
uint32_t ipc_chan_get_irq(uint32_t chan);


#endif
