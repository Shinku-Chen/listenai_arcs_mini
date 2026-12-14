#ifndef __MRPC_PM_API_SERVER_H__
#define __MRPC_PM_API_SERVER_H__

#include "mrpc_types.h"

typedef enum
{
    MRPC_MSG_ID_PM_START = MRPC_SERVICE_TYPE_PM << 24,
#if CONFIG_PM
    MRPC_MSG_ID_PM_SYNC_CONFIG,
#ifdef CONFIG_PM_CALENDAR
    MRPC_MSG_ID_PM_DISABLE_RTC_WAKEUP,
    MRPC_MSG_ID_PM_ENABLE_RTC_WAKEUP,
#endif
#endif
    MRPC_MSG_ID_PM_MAX
} ipc_msg_id_pm_t;

extern mrpc_msg_handler_t mrpc_msg_pm_handlers[MRPC_MSG_ID_PM_MAX - MRPC_MSG_ID_PM_START];

#endif