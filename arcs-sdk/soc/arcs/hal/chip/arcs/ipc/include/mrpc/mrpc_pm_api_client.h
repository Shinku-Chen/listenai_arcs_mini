#ifndef __MRPC_PM_API_CLIENT_H__
#define __MRPC_PM_API_CLIENT_H__

#if CONFIG_PM

int32_t pm_sync_config(pm_config_t * config);
#ifdef CONFIG_PM_CALENDAR

int32_t pm_remote_disable_rtc_wakeup(void);

int32_t pm_remote_enable_rtc_wakeup(uint32_t time_in_s);
#endif
#endif


#endif