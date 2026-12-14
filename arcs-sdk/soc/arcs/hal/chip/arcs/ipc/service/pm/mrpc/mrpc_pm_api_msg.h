#ifndef __MRPC_PM_API_MSG_H__
#define __MRPC_PM_API_MSG_H__
#include <stdint.h>
#include "ls_err.h"
#include "mrpc.h"
#include "pm.h"

#if CONFIG_PM
typedef struct
{
    struct mrpc_req_msg hdr;
    pm_config_t config;
} mrpc_pm_sync_config_req_t;

typedef struct
{
    struct mrpc_resp_msg hdr;
} mrpc_pm_sync_config_resp_t;

#ifdef CONFIG_PM_CALENDAR
typedef struct
{
    struct mrpc_req_msg hdr;
} mrpc_pm_disable_rtc_wakeup_req_t;

typedef struct
{
    struct mrpc_resp_msg hdr;
} mrpc_pm_disable_rtc_wakeup_resp_t;

typedef struct
{
    struct mrpc_req_msg hdr;
    uint32_t time_in_s;
} mrpc_pm_enable_rtc_wakeup_req_t;

typedef struct
{
    struct mrpc_resp_msg hdr;
} mrpc_pm_enable_rtc_wakeup_resp_t;

#endif
#endif

#endif //__MRPC_PM_API_MSG_H__