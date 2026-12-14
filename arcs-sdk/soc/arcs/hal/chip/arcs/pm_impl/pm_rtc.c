#include "pm_impl.h"
#include "log_print.h"

#if PM_CORE_PRIMARY && defined(CONFIG_PM_CALENDAR)

#include "Driver_CALENDAR.h"

#define PM_CALENDAR_MAX_YEAR 127U

static _PM_STARTUP_BSS void *pm_calendar_dev;
static _PM_STARTUP_BSS bool rtc_session_active;

static uint32_t pm_calendar_days_in_month(uint32_t year, uint32_t month)
{
    static const uint8_t days[] = {31, 28, 31, 30, 31, 30,
                                   31, 31, 30, 31, 30, 31};

    if ((month == 2U) && ((year & 3U) == 0U))
        return 29U;

    return days[month - 1U];
}

static int32_t pm_calendar_time_valid(const CSK_CALENDAR_TIME *time)
{
    if ((time->year > PM_CALENDAR_MAX_YEAR)
        || (time->month < 1U) || (time->month > 12U)
        || (time->day < 1U)
        || (time->day > pm_calendar_days_in_month(time->year, time->month))
        || (time->hour > 23U) || (time->min > 59U) || (time->sec > 59U))
        return 0;

    return 1;
}

static int32_t pm_calendar_add_seconds(const CSK_CALENDAR_TIME *time,
                                       uint32_t delay_s,
                                       CSK_CALENDAR_ALARM *alarm)
{
    uint64_t seconds;
    uint64_t days;

    if (!pm_calendar_time_valid(time))
    {
        pm_err("[PM] invalid calendar time: %u-%u-%u %u:%u:%u\n",
               time->year, time->month, time->day,
               time->hour, time->min, time->sec);
        return -1;
    }

    seconds = (uint64_t)time->sec + delay_s;
    alarm->sec = seconds % 60U;
    seconds = (seconds / 60U) + time->min;
    alarm->min = seconds % 60U;
    seconds = (seconds / 60U) + time->hour;
    alarm->hour = seconds % 24U;
    days = seconds / 24U;

    alarm->year = time->year;
    alarm->month = time->month;
    alarm->day = time->day;
    while (days != 0U)
    {
        uint32_t month_days = pm_calendar_days_in_month(alarm->year,
                                                         alarm->month);
        uint32_t days_left = month_days - alarm->day;

        if (days <= days_left)
        {
            alarm->day += days;
            break;
        }

        days -= days_left + 1U;
        alarm->day = 1U;
        if (++alarm->month > 12U)
        {
            alarm->month = 1U;
            if (++alarm->year > PM_CALENDAR_MAX_YEAR)
                return -1;
        }
    }

    return 0;
}

void pm_rtc_reset(void)
{
    pm_calendar_dev = NULL;
    rtc_session_active = false;
}

int32_t pm_rtc_session_init(void)
{
    CSK_CALENDAR_TIME time;
    CSK_CALENDAR_TIME initial_time = {
        .year = 0U,
        .month = 1U,
        .weekend = 0U,
        .day = 1U,
        .hour = 0U,
        .min = 0U,
        .sec = 0U,
    };

    if (rtc_session_active)
        return 0;
    if (pm_calendar_dev != NULL)
        return -1;

    pm_calendar_dev = CALENDAR();
    if (CALENDAR_Initialize(pm_calendar_dev, NULL, NULL) != CSK_DRIVER_OK)
        goto failed;
    if (CALENDAR_PowerControl(pm_calendar_dev, CSK_POWER_FULL) != CSK_DRIVER_OK)
        goto failed_initialized;
    if (CALENDAR_Control(pm_calendar_dev,
                         CSK_CALENDAR_CTRL_CALIBRATION_EN,
                         1) != CSK_DRIVER_OK)
        goto failed_powered;
    if (CALENDAR_GetTime(pm_calendar_dev, &time) != CSK_DRIVER_OK)
        goto failed_calibration;
    if (!pm_calendar_time_valid(&time)
        && (CALENDAR_SetTime(pm_calendar_dev, &initial_time) != CSK_DRIVER_OK))
        goto failed_calibration;

    rtc_session_active = true;
    return 0;

failed_calibration:
    CALENDAR_Control(pm_calendar_dev, CSK_CALENDAR_CTRL_CALIBRATION_EN, 0);
failed_powered:
    CALENDAR_PowerControl(pm_calendar_dev, CSK_POWER_OFF);
failed_initialized:
    CALENDAR_Uninitialize(pm_calendar_dev);
failed:
    pm_rtc_reset();
    return -1;
}

int32_t pm_rtc_session_deinit(void)
{
    int32_t ret = 0;

    if (!rtc_session_active || (pm_calendar_dev == NULL))
        return 0;

    if (CALENDAR_Control(pm_calendar_dev,
                         CSK_CALENDAR_CTRL_ALARM_EN,
                         0) != CSK_DRIVER_OK)
        ret = -1;
    if (CALENDAR_Control(pm_calendar_dev,
                         CSK_CALENDAR_CTRL_CALIBRATION_EN,
                         0) != CSK_DRIVER_OK)
        ret = -1;
    if (CALENDAR_PowerControl(pm_calendar_dev, CSK_POWER_OFF) != CSK_DRIVER_OK)
        ret = -1;
    if (CALENDAR_Uninitialize(pm_calendar_dev) != CSK_DRIVER_OK)
        ret = -1;
    pm_rtc_reset();

    return ret;
}

int32_t pm_rtc_arm_wakeup(uint32_t delay_s)
{
    CSK_CALENDAR_ALARM alarm;
    CSK_CALENDAR_TIME time;

    if (!rtc_session_active || (pm_calendar_dev == NULL) || (delay_s == 0U))
        return -1;
    if (CALENDAR_GetTime(pm_calendar_dev, &time) != CSK_DRIVER_OK)
        return -2;
    if (pm_calendar_add_seconds(&time, delay_s, &alarm) != 0)
        return -3;
    if (CALENDAR_SetAlarm(pm_calendar_dev, &alarm) != CSK_DRIVER_OK)
        return -4;
    if (CALENDAR_Control(pm_calendar_dev,
                         CSK_CALENDAR_CTRL_ALARM_EN,
                         1) != CSK_DRIVER_OK)
        return -5;

    return 0;
}

#endif
