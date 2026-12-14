/****************************************************************************************
 *
 * @file wifi_ps_hw.c
 *
 * @brief WiFi power save
 *
 * Copyright (C) ListenAI 2023
 *
 * Created on: Dec 11, 2023
 *
 *
 ****************************************************************************************
 */
#include <stdio.h>
#include <stdbool.h>
#include "rtos_al.h"
#include "arcs_ap.h"
#include "wifi_ps_hw.h"
#include "rf_drv.h"
#if defined(CONFIG_PM) && (CONFIG_PM)
#include "pm.h"
#include "vrtc.h"
#endif
#include "PowerManager.h"


extern void wifi_pm_dev_ops_register(void *pm_dev_register, void *pm_dev_get_startup_time);

extern void wifi_ps_hw_register(struct wifi_ps_hw_ops *ops);
extern int32_t wifi_ps_hw_register_ext(const struct wifi_ps_hw_ext *ops,
                                       uint32_t *accepted_features) __attribute__((weak));

#if defined(CONFIG_PM) && (CONFIG_PM)
extern bool pm_ls_light_sleep_enabled(void);
#endif

static void wifi_ps_hw_set_mac_wakup_irq(bool enable)
{
    IP_WIFI_CTRL->REG_WIFI_CTRL_DOZE_WAKE_INT.bit.CFG_PLFDOZEWAKEUPCLR = 1;
    if (enable)
    {
        IP_WIFI_CTRL->REG_WIFI_CTRL_DOZE_WAKE_INT.bit.CFG_PLFDOZEWAKEUPEN = 1;
        IP_WIFI_CTRL->REG_WIFI_CTRL_DOZE_WAKE_INT.bit.CFG_MASKPLFDOZEWAKEUP = 1;
    }
    else
    {
        IP_WIFI_CTRL->REG_WIFI_CTRL_DOZE_WAKE_INT.bit.CFG_PLFDOZEWAKEUPEN = 0;
        IP_WIFI_CTRL->REG_WIFI_CTRL_DOZE_WAKE_INT.bit.CFG_MASKPLFDOZEWAKEUP = 0;
    }
}

static int32_t wifi_ps_hw_suspend(uint32_t sleep_time, int32_t power_off)
{
    ls_rf_suspend(RF_MODE_WIFI, 1);

    if (!power_off)
    {
        wifi_ps_hw_set_mac_wakup_irq(true);
    }

    return 0;
}

_PM_TEXT_TEXT static int32_t wifi_ps_hw_resume(int32_t power_off)
{
#if defined(CONFIG_PM) && (CONFIG_PM)
    /* This radio sleep has ended, including early GPIO wakes and Wi-Fi off. */
    vrtc_cancel_wakeup_timer();
#endif
    ls_rf_resume(RF_MODE_WIFI, power_off);
    if (power_off)
    {
        while (IP_AON_CTRL->REG_PMU_CORE_CTRL0.bit.WF_STATE_CURR);
    }

    return 0;
}

static void wifi_ps_hw_set_beacon_intv(uint16_t bcn_intv)
{
    IP_AON_CTRL->REG_AON_WF_CTRL1.bit.CFG_BEACONINT = bcn_intv;
}

static void wifi_ps_hw_set_dtim(uint8_t dtim_period)
{
    IP_AON_CTRL->REG_AON_WF_CTRL1.bit.CFG_DTIMPERIOD = dtim_period;
}

static void wifi_ps_hw_set_listen_intv(uint16_t listen_intv)
{
    IP_AON_CTRL->REG_AON_WF_CTRL0.bit.CFG_LISTENINTERVAL = listen_intv;
}

static void wifi_ps_hw_enable_dtim_wakeup(bool enable)
{
    if (enable)
        IP_AON_CTRL->REG_AON_WF_CTRL1.bit.CFG_WAKEUPDTIMEN = 1;
    else
        IP_AON_CTRL->REG_AON_WF_CTRL1.bit.CFG_WAKEUPDTIMEN = 0;
}

static void wifi_ps_hw_aon_wakup_isr(void)
{
    IP_AON_CTRL->REG_AON_WF_SLEEP_ONLY_WKUP_IRQ.bit.CFG_WF_LP_ONLY_WKUP_CLR = 1;
    IP_AON_CTRL->REG_WAKEUP_ICR.bit.WF_WAKEUP_ICR = 1;
}

static void wifi_ps_hw_mac_wakup_isr(void)
{
    IP_WIFI_CTRL->REG_WIFI_CTRL_DOZE_WAKE_INT.bit.CFG_PLFDOZEWAKEUPCLR = 1;
}

static int32_t wifi_ps_hw_check_idle(void)
{
    if (IP_AON_CTRL->REG_AON_WF_BCNINTCNT_RPT.bit.BCNINTCNT > 5000)
        return 1;

    return 0;
}

static void wifi_ps_hw_set_wakeup(uint32_t time)
{
    time = time >> 5;/*In units of 32us*/
    IP_AON_CTRL->REG_AON_WF_WAKEUP_TIME.bit.CFG_CORE_RADIOWAKEUPTIME = time;
}

static void wifi_ps_hw_set_wakeup_timer(uint32_t sleep_time, void (*handler) (int32_t args))
{
#if defined(CONFIG_PM) && (CONFIG_PM)
    uint64_t deadline_us = vrtc_get_time_us() + sleep_time;

    vrtc_set_wakeup_timer(deadline_us, handler, 1U << PMU_WAKEUP_WIFI);
#endif
}

#if defined(CONFIG_PM) && (CONFIG_PM)
static uint32_t wifi_ps_hw_tick_to_us(uint32_t ticks)
{
    return vrtc_tick_to_us(ticks);
}
#endif

int32_t wifi_ps_hw_init(void)
{
    int32_t ret;
    struct wifi_ps_hw_ops ops =
    {
        .suspend = wifi_ps_hw_suspend,
        .resume  = wifi_ps_hw_resume,
        .check_idle    = wifi_ps_hw_check_idle,
        .aon_wakup_isr = wifi_ps_hw_aon_wakup_isr,
        .mac_wakup_isr = wifi_ps_hw_mac_wakup_isr,
        .set_beacon_intv = wifi_ps_hw_set_beacon_intv,
        .set_listen_intv = wifi_ps_hw_set_listen_intv,
        .set_dtim = wifi_ps_hw_set_dtim,
        .enable_dtim_wakeup = wifi_ps_hw_enable_dtim_wakeup,
        .set_wakeup_time    = wifi_ps_hw_set_wakeup
	};

    wifi_ps_hw_register(&ops);

    if (wifi_ps_hw_register_ext)
    {
        uint32_t accepted_features;

        struct wifi_ps_hw_ext ext_ops = {
            .size = sizeof(ext_ops),
            .feature_bits = WIFI_PS_HW_EXT_FEAT_SET_MAC_WAKUP_IRQ
        #if defined(CONFIG_PM) && (CONFIG_PM)
                        | WIFI_PS_HW_EXT_FEAT_LS_LIGHT_SLEEP_ENABLED
                        | WIFI_PS_HW_EXT_FEAT_SET_WAKEUP_TIMER
                        | WIFI_PS_HW_EXT_FEAT_TICK_TO_US
        #endif
             ,
            .set_mac_wakup_irq = wifi_ps_hw_set_mac_wakup_irq,
        #if defined(CONFIG_PM) && (CONFIG_PM)
            .ls_light_sleep_enabled = pm_ls_light_sleep_enabled,
            .set_wakeup_timer = wifi_ps_hw_set_wakeup_timer,
            .tick_to_us = wifi_ps_hw_tick_to_us
        #endif
        };

        ret = wifi_ps_hw_register_ext(&ext_ops, &accepted_features);
        if (ret)
            return ret;

        (void)accepted_features;
    }

#if defined(CONFIG_PM) && (CONFIG_PM)
    wifi_pm_dev_ops_register(pm_device_register, pm_get_startup_time);
#else
    wifi_pm_dev_ops_register(NULL, NULL);
#endif

    /*wifi aon cfg*/
    IP_AON_CTRL->REG_AON_WF_CTRL1.bit.CFG_BEACONINT  = 100;
    IP_AON_CTRL->REG_AON_WF_CTRL1.bit.CFG_DTIMPERIOD = 1;
    IP_AON_CTRL->REG_AON_WF_CTRL0.bit.CFG_LISTENINTERVAL = 0;
    IP_AON_CTRL->REG_AON_WF_CTRL1.bit.CFG_WAKEUPDTIMEN   = 1;
    IP_AON_CTRL->REG_AON_WF_CTRL1.bit.CFG_SLEEP_RCCALI_EN  = 0;
    IP_AON_CTRL->REG_AON_WF_CTRL2.bit.CFG_RCCAL_RESULT_SEL = 1;
    IP_AON_CTRL->REG_POWER_WKUP_CTRL1.bit.EN_WF_ST_CK      = 1;
    IP_AON_CTRL->REG_AON_WF_SLEEP_ONLY_WKUP_IRQ.bit.CFG_WF_LP_ONLY_WKUP_IRQ_EN = 1;
    IP_AON_CTRL->REG_AON_WF_SLEEP_ONLY_WKUP_IRQ.bit.CFG_WF_LP_ONLY_WKUP_MASK   = 1;
    IP_AON_CTRL->REG_AON_WF_WAKEUP_TIME.bit.CFG_CORE_RADIOWAKEUPTIME = 130;
    IP_AON_CTRL->REG_AON_WF_WAKEUP_TIME.bit.CFG_WF_RADIOWAKEUPTIME   = 64;

#if defined(CONFIG_PM) && defined(CONFIG_PM_PSRAM)
    #if 0 /*One power supply*/
    IP_AON_CTRL->REG_AON_FRC_CTRL0.bit.EN_LDO_VMEM_FORCEDATA = 1;
    IP_AON_CTRL->REG_AON_FRC_CTRL0.bit.EN_LDO_VMEM_FORCE = 1;

    IP_AON_CTRL->REG_AON_FRC_CTRL1.bit.EN_LDO_PA_FORCEDATA = 1;
    IP_AON_CTRL->REG_AON_FRC_CTRL1.bit.EN_LDO_PA_FORCE = 1;

    IP_AON_CTRL->REG_AON_FRC_CTRL1.bit.EN_BG_FINE_FORCEDATA = 1;
    IP_AON_CTRL->REG_AON_FRC_CTRL1.bit.EN_BG_FINE_FORCE = 1;

    #else
#if defined(CONFIG_ARCS_HAL_WCND_WIFI_PS_LDOVMEM_TUNE)
    IP_AON_CTRL->REG_AON_LDO_VMEM.bit.TUNE_LDOVMEM = 5; /*For vddio2 buck*/
#endif
#if defined(CONFIG_ARCS_HAL_WCND_WIFI_PS_LDOCORE_TUNE)
    IP_AON_CTRL->REG_AON_TUNE1.bit.TUNE_LDOCORE = 53; /*For vddcore buck*/
    IP_AON_CTRL->REG_EFU_LOAD_REG.bit.LDEFU_TUNE_LDOCORE = 1;
#endif
    #endif
#endif

    //IP_NEW_DFE->REG_AGC_TOP_CFG0.bit.REG_CD_EN = 0;

    return 0;
}
