/****************************************************************************************
 *
 * @file wifi_ps_hw.h
 *
 * @brief WiFi power save
 *
 * Copyright (C) ListenAI 2024
 *
 * Created on: Dec 7, 2024
 *
 *
 ****************************************************************************************
 */
#ifndef _WIFI_PS_HW_H_
#define _WIFI_PS_HW_H_

#include <stdbool.h>
#include <stdint.h>

#define WIFI_PS_HW_EXT_FEAT_SET_MAC_WAKUP_IRQ            (1U << 0)
#define WIFI_PS_HW_EXT_FEAT_LS_LIGHT_SLEEP_ENABLED       (1U << 1)
#define WIFI_PS_HW_EXT_FEAT_SET_WAKEUP_TIMER             (1U << 2)
#define WIFI_PS_HW_EXT_FEAT_TICK_TO_US                   (1U << 3)


struct wifi_ps_hw_ops {
    /*Before entering sleep, it is necessary to set the clock, power domains,
     * and other operations that depend on the hardware of the system platform*/
    int32_t (*suspend)(uint32_t sleep_time, int32_t suspend);
    /*Operations to wakeup wifi hardware*/
    int32_t (*resume)(int32_t suspend);
    int32_t (*check_idle)(void);
    void (*aon_wakup_isr)(void);
    void (*mac_wakup_isr)(void);
    void (*set_beacon_intv)(uint16_t bcn_intv);
    void (*set_listen_intv)(uint16_t listen_intv);
    void (*set_dtim)(uint8_t dtim_period);
    void (*enable_dtim_wakeup)(bool enable);
    void (*set_wakeup_time)(uint32_t time);
};

/*
 * Optional extensions to the frozen wifi_ps_hw_ops ABI.
 * New fields may only be appended.  The provider sets size to sizeof(*ops)
 * and advertises only callbacks it initializes in feature_bits.
 */
struct wifi_ps_hw_ext {
    uint32_t size;
    uint32_t feature_bits;
    void (*set_mac_wakup_irq)(bool enable);
    bool (*ls_light_sleep_enabled)(void);
    void (*set_wakeup_timer)(uint32_t sleep_time, void (*handler) (int32_t args));
    uint32_t (*tick_to_us)(uint32_t ticks);
};

int32_t wifi_ps_hw_init(void);

#endif
