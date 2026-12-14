/* Compatibility header. Scheduler implementation is part of bt_task_core.c. */
#ifndef BT_TASK_SCHEDULER_H_
#define BT_TASK_SCHEDULER_H_

#include <stdint.h>
#include "os_task_init.h"

uint8_t bt_send_schedule_notify_isr(void);
uint8_t bt_send_schedule_notify(void);
void bt_rcv_schedule_notify(void);
os_task_cb_t *bt_stack_if_get_cb(void);

#endif /* BT_TASK_SCHEDULER_H_ */
