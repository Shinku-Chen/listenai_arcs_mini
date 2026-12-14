/**
 ****************************************************************************************
 *
 * @file rf_drv.h
 *
 * @brief definitions and declarations of RF driver
 *
 * Copyright (C) ListenAI 2020-2023
 *
 * Created on: Nov 30, 2023
 *
 *      Author: leifeng
 *
 ****************************************************************************************
 */

#ifndef _RF_DRV_H_
#define _RF_DRV_H_

#define RFIF_DELAY1_DEF (0x77)
#define RFIF_DELAY2_DEF (0x77)
#define RFIF_DELAY3_DEF (0x2)
#define RFIF_DELAY4_DEF (0x2)
#define RFIF_DELAY5_DEF (0x3bf)
#define RFIF_DELAY7_DEF (0x77)
#define RFIF_DELAY8_DEF (0x77)
#define RFIF_DELAY9_DEF (0x2)

#define RFIF_DELAY8_FINE_TUNE (320)
#define RFIF_DELAY9_FINE_TUNE (127)

/*us*1000*/
#define RFIF_DELAY1_US  4958
#define RFIF_DELAY2_US  4958
#define RFIF_DELAY3_US  83
#define RFIF_DELAY4_US  83
#define RFIF_DELAY5_US  39958
#define RFIF_DELAY7_US  4958
#define RFIF_DELAY8_US  3200
#define RFIF_DELAY9_US  2500

#include <stdint.h>
#include <stdbool.h>

/* rf_entry.params.version is the RF_OPS API version (NOT hardware revision).
 * Bump it whenever a new field is appended to struct rf_ops, so that a wifi
 * lib built against a newer rf_drv.h can probe it at runtime and decide
 * whether the new field exists in the arcs it is linked against.
 *   1: baseline (no dpd_cali_from_nv)
 *   2: + dpd_cali_from_nv
 * Older arcs that still returns 1 (the historical rf_get_version() value) is
 * correctly detected as "baseline" without needing a recompile. */
#define RF_OPS_API_VER_BASE         1
#define RF_OPS_API_VER_DPD_FROM_NV  2
#define RF_OPS_API_VER_CURRENT      RF_OPS_API_VER_DPD_FROM_NV

typedef struct rf_params {
    uint8_t version;
    uint8_t init_done;
} RF_PARAMS, *P_RF_PARAMS;

/* Unified cross-platform accessor: arcs uses params.version (reused as the API
 * version), apus uses a dedicated params.api_version. wifi lib (rwnx.c) calls
 * this macro so the same source builds on both platforms. */
#define RF_ENTRY_API_VERSION(entry) ((entry).params.version)

enum {
    RF_MODE_WIFI,
    RF_MODE_BT
};

typedef const struct rf_ops {
    void (*init)(void);
    void (*set_channel)(uint16_t freq);
    void (*sw_reset)(void);
    uint8_t (*get_version)(void);
    void (*set_wf_ppa_gain)(uint8_t index, uint8_t ppa_val);
    uint8_t (*get_wf_ppa_gain)(uint8_t index);
    void (*set_bt_ppa_gain)(uint8_t index, uint8_t ppa_val);
    uint8_t (*get_bt_ppa_gain)(uint8_t index);
    void (*set_wf_abb_gain)(uint8_t index, uint8_t abb_val);
    uint8_t (*get_wf_abb_gain)(uint8_t index);
    void (*set_wf_dig_gain)(uint8_t index, uint16_t dig_val);
    uint16_t (*get_wf_dig_gain)(uint8_t index);
    int32_t (*suspend)(int32_t rf_mode);
    int32_t (*resume)(int32_t rf_mode);
    void (*update_cal_addr)(uint32_t start, uint32_t end);
    int32_t (*calc_temp)(float vptat);
    bool (*temp_rf_por_config)(int32_t temp, bool realtime);
    uint32_t (*get_wf_factory_partition_addr)(void);
    bool (*dpd_cali_from_nv)(void);
} RF_OPS, *P_RF_OPS;

typedef struct rf_entry {
    RF_PARAMS params;
    P_RF_OPS ops;
} RF_ENTRY, *P_RF_ENTRY;

extern RF_ENTRY rf_entry;

#define SIGN(q, bit) (((q) >= (1 << (bit) >> 1)) ? ((q) - (1 << (bit))) : (q))

/*
 * FUNCTIONS DECLARATION
 ****************************************************************************************
 */
extern int rf_udelay(uint32_t us);
extern void ls_rf_probe(void);
extern void ls_rf_sw_reset(void);
extern void ls_rf_set_channel(uint16_t freq);
extern uint8_t ls_rf_get_version(void);
extern void ls_rf_set_wf_ppa_gain(uint8_t index, uint8_t ppa_val);
extern uint8_t ls_rf_get_wf_ppa_gain(uint8_t index);
extern void ls_rf_set_bt_ppa_gain(uint8_t index, uint8_t ppa_val);
extern uint8_t ls_rf_get_bt_ppa_gain(uint8_t index);
extern void ls_rf_set_wf_abb_gain(uint8_t index, uint8_t abb_val);
extern uint8_t ls_rf_get_wf_abb_gain(uint8_t index);
extern void ls_rf_set_wf_dig_gain(uint8_t index, uint16_t dig_val);
extern uint16_t ls_rf_get_wf_dig_gain(uint8_t index);
#if RF_BOARD_VER == 2 //Taoyun
bool rf_por_temp_config(int32_t temp, uint32_t ref);
#else
bool rf_por_temp_config(int32_t temp);
void rf_pa_bias_config(uint32_t ref, int32_t temp);
#endif

/* Runtime override of the temperature compensation tables.
 * Row count is board-locked; rf_temp_reg_map_set() rejects a row_cnt that does
 * not match the compiled table. After overriding, replay POR via
 * ls_temp_rf_por_config(temp, true) to apply immediately. Returns 0 on success,
 * -1 on bad args. */
int rf_temp_reg_map_set(const int8_t (*rows)[2], uint8_t row_cnt);
int rf_temp_reg_map_set_row(uint8_t idx, int8_t c0, int8_t c1);
int rf_temp_reg_bt_map_set(const int8_t (*rows)[2], uint8_t row_cnt);
int rf_temp_reg_bt_map_set_row(uint8_t idx, int8_t c0, int8_t c1);

/* Apply compile-time single-row overrides from Makefile
 * (CFG_TEMP_REG_MAP_ROW_<idx>). No-op when no row macros are defined.
 * RF_BOARD_VER==2 never reaches here: nv_fixzone_apply_temp_reg_map() is
 * guarded by #if. Called from nv_fixzone_load_rf_config() as the golden
 * fallback when NV has no table. */
void rf_temp_reg_map_apply_overrides(void);
/* BT counterpart: CFG_TEMP_REG_BT_MAP_ROW_<idx>. Same golden-fallback role for
 * the BT temperature compensation table. RF_BOARD_VER==2 never reaches here
 * (no temp_reg_bt_map on that board; nv_fixzone_apply_temp_reg_map() guarded). */
void rf_temp_reg_bt_map_apply_overrides(void);
int32_t ls_rf_suspend(int32_t rf_mode, int32_t power_off);
int32_t ls_rf_resume(int32_t rf_mode, int32_t power_off);
void wf_crm_rcclkforce_setf(uint8_t rcclkforce);
void wf_macbyp_clken_set(uint32_t value);
extern void rf_set_channel_sx(uint16_t freq);

void rf_start_test_tone(uint16_t channel, uint8_t power);
void rf_stop_test_tone(void);
void rf_set_tx_power(uint8_t power);


#endif//_RF_DRV_H_
