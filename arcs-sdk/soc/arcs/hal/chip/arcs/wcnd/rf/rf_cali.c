/**
 ****************************************************************************************
 *
 * @file rf_cali.c
 *
 * @brief functions of RF calibraion module
 *
 * Copyright (C) ListenAI 2020-2023
 *
 * Created on: Sep 15, 2023
 *
 *      Author: leifeng
 *
 ****************************************************************************************
 */


#include <string.h>
#include <stdio.h>
#include "rf_log.h"
#include "rf_fxp.h"
#include "rf_cali.h"
#include "DpdEst.h"
#include "arcs_ap.h"
#include "FbSignal.h"
#include "TxSignal.h"
#if DPD_LUNA
#include "luna.h"
#include "DpdEstLuna.h"
#endif
#include "nv_otp.h"
#include "rf_cali_chk.h"
#include "wifi_api.h"
#include "wf_soc_drv.h"
#include "ls_misc.h"

#define __STATIC
#define NEW_DFE IP_NEW_DFE
#define RFIF IP_RFIF

#ifndef ARRAY_SIZE
#define ARRAY_SIZE(array) (sizeof(array) / sizeof((array)[0]))
#endif

#if (RFCALI_WF_EN == 1) || (RFCALI_BT_EN == 1)
#define BOOT_BT_TXIQ_CALI_EN 1
#else
#define BOOT_BT_TXIQ_CALI_EN 0
#endif

#if (RFCALI_WF_EN == 1) || (RFCALI_BT_EN == 1)
#define BOOT_BT_TXDC_CALI_EN 1
#else
#define BOOT_BT_TXDC_CALI_EN 0
#endif

#if defined(RFCALI_WF_EN)
extern RF_CALI_OPS wf_cali_ops;
#endif
#if defined(RFCALI_BT_EN)
extern RF_CALI_OPS bt_cali_ops;
uint8_t dcoc_diff_thred = 10;
RF_CALI_RXDCOC_WORD g_bt_rxdc_comp[3][3];
RF_CALI_RXIQ_WORD g_bt_rxiq_comp;
RF_CALI_TXDC_WORD g_bt_txdc_comp;
RF_CALI_TXIQ_WORD g_bt_txiq_comp;
uint8_t g_bt_rxrc_comp;
#endif

//#define PPA_CAP_USE_SOFT_CALC
#define FB_VEC_SIZE 4096
#define POWER_MEASURE_TIMES 32
#define POWER_MEASURE_THRESHOLD_LOW  200000
#define POWER_MEASURE_THRESHOLD_HIGH 420000
#define CALI_CHECK_RESULT
#define MEM_RD32(addr)              (*(volatile uint32_t *)(addr))
#define MEM_WR32(addr, value)       (*(volatile uint32_t *)(addr)) = (value)
#if DPD_LUNA
#define __HAL_CRM_LUNA_CLK_ENABLE()    \
do { \
    IP_AP_CFG->REG_CLK_CFG0.bit.ENA_LUNA_CLK = 0x1; \
} while(0)

#endif

volatile uint8_t wifi_cali[WIFI_CALI_BUF_SIZE] __attribute__ ((section("WIFI_CALI"), retain));

RF_CALI_ENTRY rf_cali = {
    .owner = &rf_entry,
    .params = {
        .mode = RFCALI_MODE_WF,
        .rxdcoc_disable = 0,
        .rxrc_disable = 0,
        .rxiq_disable = 0,
        .txiq_disable = 0,
        .txiq_iter_times = 10,
        .txdpd_disable = 0,
        .txdpd_tbl_idx = 0xff,
        .txdpd_iter_times = 5,
        .txdpd_fb_gain = 0xff,
    },
    .ops = NULL,
    .redo_cali = NULL,
};

uint32_t  CALI_MEM_START_ADDR;
uint32_t  CALI_MEM_MID_ADDR;
uint32_t  CALI_MEM_END_ADDR;
uint32_t CALI_MEM_START_OFFSET;
uint32_t CALI_MEM_MID_OFFSET;
uint32_t CALI_MEM_END_OFFSET;

extern int32_t wf_cali_read_hw_power(void);
extern int32_t wf_cali_read_hw_power_without_dc(void);


/*===================================================================================
*
* function: add sign for compensation value
* rxdc compensation value is not a sign value, only set flag in the highest bit
*
* compensation value:  bit7     bit6    bit5    bit4    bit3    bit2    bit1    bit0
*                    |         |                                                    |
*                    |         |                                                    |
*                    |direction|                        value                       |
*
* direction:  0: positive value, 1: negative value
*
 ===================================================================================*/
#define rmv_dirc(x) ((x)>=0x80? (-(x-0x80)):(x))

//#define SIGN(q, bit) (((q) >= (1 << (bit) >> 1)) ? ((q) - (1 << (bit))) : (q))
#define CALI_RUNTIME_STATE_IDLE 0
#define CALI_RUNTIME_STATE_ONGOING 1
RF_CALI_DPD_CFG dpd_base_table[DPD_COMP_TABLE_CNT] = {
    {13, 12, 2},
    {14, 14, 3},
    {15, 16, 4},
    {16, 18, 5}
};
RF_CALI_DPD_CFG dpd_cfg_table[DPD_COMP_TABLE_CNT] = {0};
#ifndef ARRAY_SIZE
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#endif

RF_CALI_POWER_DB_TBL power_db_table[] = {
{0	, 231725},  // -0.5dbm
{1	, 291725},  // 0.5dbm
{2	, 367260},  // 1.5dbm
{3	, 462353},  // 2.5dbm
{4	, 582067},  // 3.5dbm
{5	, 732780},  // 4.5dbm
{6	, 922515},  // 5.5dbm
{7	, 1161377}, // 6.5dbm
{8	, 1462087}, // 7.5dbm
{9	, 1840659}, // 8.5dbm
{10	, 2317252}  // 9.5dbm
};

static int8_t pwr_idx_dc = 16;
static int8_t pwr_idx_iq = 14;
static volatile uint8_t cali_runtime_state = CALI_RUNTIME_STATE_IDLE;


__STATIC void rf_cali_rxdcoc_sel_sc(uint8_t mode, int16_t dc_i, int16_t dc_q)
{
    uint8_t sc_i = 1;
    uint8_t sc_q = 1;

    if (mode == RFCALI_MODE_WF)
    {
        if (abs(dc_i) < 867) // dc_i < 260mv (260/(1200/2^12)=867)
        {
            // 0-260mv
            RF_LOGD("set SC_I = 1");
            sc_i = 1;
        }
        else if (abs(dc_i) < 1733) // dc_i < 520mv (520/(1200/2^12)=1733)
        {
            // 260-520mv
            RF_LOGD("set SC_I = 2");
            sc_i = 2;
        }
        else if (abs(dc_i) < 2047) // dc_i < 780mv (780/(1200/2^12)=2047)
        {
            // 520-780mv
            RF_LOGD("set SC_I = 3");
            sc_i = 3;
        }
        else
        {
            // >780mv
            RF_LOGD("set SC_I = 4");
            sc_i = 4;
        }

        if (abs(dc_q) < 867) // dc_q < 260mv (260/(1200/2^12)=867)
        {
            // 0-260mv
            RF_LOGD("set SC_Q = 1");
            sc_q = 1;
        }
        else if (abs(dc_q) < 1733) // dc_q < 520mv (520/(1200/2^12)=1733)
        {
            // 260-520mv
            RF_LOGD("set SC_Q = 2");
            sc_q = 2;
        }
        else if (abs(dc_q) < 2047) // dc_q < 780mv (780/(1200/2^12)=2047)
        {
            // 520-780mv
            RF_LOGD("set SC_Q = 3");
            sc_q = 3;
        }
        else
        {
            // >780mv
            RF_LOGD("set SC_Q = 4");
            sc_q = 4;
        }
    }
    else
    {
        //if (abs(dc_i) < 1195) // dc_i < 350mv, 350/(1200/2^12)=1195
        if (abs(dc_i) < 1000) // dc_i < 300mv, 300/(1200/2^12)=1000
        {
            // 0-400mv
            RF_LOGD("set SC_I = 1");
            sc_i = 1;
        }
        else if (abs(dc_i) < 2047) // -2048 <= dc_i[0:11] <= 2047
        {
            // 0-800mv
            RF_LOGW("set SC_I = 2");
            sc_i = 2;
        }
        else
        {
            // 0-1200mv
            RF_LOGE("set SC_I = 3");
            sc_i = 3;
        }

        //if (abs(dc_q) < 1195) // dc_q < 350mv, 350/(1200/2^12)=1195
        if (abs(dc_q) < 1000) // dc_q < 300mv, 300/(1200/2^12)=1000
        {
            // 0-400mv
            RF_LOGD("set SC_Q = 1");
            sc_q = 1;
        }
        else if (abs(dc_q) < 2047) // -2048 <= dc_q[0:11] <= 2047
        {
            // 0-800mv
            RF_LOGW("set SC_Q = 2");
            sc_q = 2;
        }
        else
        {
            // 0-1200mv
            RF_LOGE("set SC_Q = 3");
            sc_q = 3;
        }
    }

    set_sc_i(mode, sc_i);
    set_sc_q(mode, sc_q);
#if defined(RF_SELF_CALI_FROM_NV)
    nv_update_selfcali_wf_rx_params(NULL, NULL, NULL, &sc_i, &sc_q, NULL, NULL);
#endif
    return;
}

__STATIC int8_t rf_cali_rxdcoc(uint16_t freq, uint8_t lna_gain, uint8_t sc_auto)
{
    int32_t dc_i;
    int32_t dc_q;
    int32_t dc_i_p;
    int32_t dc_q_p;
    int32_t dc_i_c;
    int32_t dc_q_c;
    int32_t dc_i_n = 0;
    int32_t dc_q_n = 0;
    int8_t word_i = 0;
    int8_t word_q = 0;
    int8_t direction_i;
    int8_t direction_q;
    uint8_t last_measure_i = 0;
    uint8_t last_measure_q = 0;
    int8_t i;
    uint8_t mode = rf_cali.params.mode;
    P_RF_CALI_OPS cali = rf_cali.ops;

    //RF_LOGD("rf_cali_rxdcoc\n");
    cali->rxdcoc_init(freq, lna_gain);
    if (cali->rxdcoc_measure(&dc_i, &dc_q, word_i, word_q))
        goto fail;

    RF_LOGD("inital freq=%d lna_gain=%d\n", freq, lna_gain);
    RF_LOGD("inital dc_i=%d word_i=%d\n", dc_i, word_i);
    RF_LOGD("inital dc_q=%d word_q=%d\n", dc_q, word_q);
    direction_i = (dc_i > 0) ? 1 : 0;
    direction_q = (dc_q > 0) ? 1 : 0;

    if (sc_auto)
    {
        rf_cali_rxdcoc_sel_sc(mode, dc_i, dc_q);
    }

    if (mode == RFCALI_MODE_WF) {
        word_i = (direction_i) ? 0x80 : 0x0;
        word_q = (direction_q) ? 0x80 : 0x0;
    } else {
        word_i = (direction_i) ? 0x0 : 0x80;
        word_q = (direction_q) ? 0x0 : 0x80;
    }

    for (i = 6; i >= 0; i--)
    {
        word_i |= (1 << i);
        word_q |= (1 << i);
        if (cali->rxdcoc_measure(&dc_i, &dc_q, word_i, word_q))
            goto fail;
        RF_LOGD("iter(%d) dc_i=%d word_i=%d\n", i, dc_i, word_i);
        RF_LOGD("iter(%d) dc_q=%d word_q=%d\n", i, dc_q, word_q);
        if (i == 0) {
            dc_i_c = dc_i;
            dc_q_c = dc_q;
            break;
        }
        if ((!direction_i && dc_i > 0) || (direction_i && dc_i < 0))
            word_i &= ~(1 << i);
        if ((!direction_q && dc_q > 0) || (direction_q && dc_q < 0))
            word_q &= ~(1 << i);
    }

    word_i &= ~0x1;
    word_q &= ~0x1;
    if (cali->rxdcoc_measure(&dc_i_p, &dc_q_p, word_i, word_q))
        goto fail;

    if (abs(dc_i_p) > abs(dc_i_c)) {
        word_i |= 0x1;
        word_i++;
        last_measure_i = 1;
    }
    if (abs(dc_q_p) > abs(dc_q_c)) {
        word_q |= 0x1;
        word_q++;
        last_measure_q = 1;
    }
    if (last_measure_i || last_measure_q) {
        if (cali->rxdcoc_measure(&dc_i_n, &dc_q_n, word_i, word_q))
            goto fail;
        if (last_measure_i && (abs(dc_i_c) < abs(dc_i_n)))
            word_i--;
        if (last_measure_q && (abs(dc_q_c) < abs(dc_q_n)))
            word_q--;
    }
    if (cali->rxdcoc_detect_interference && cali->rxdcoc_detect_interference(&word_i, &word_q)) {
        RF_LOGE("RXDCOC failed @freq=%d since detect interference\n", freq);
        goto fail;
    }
    if (cali->rxdcoc_result(&word_i, &word_q, 1)) {
        RF_LOGE("RXDCOC save result failed\n");
        goto fail;
    }

#if defined(RF_SELF_CALI_FROM_NV)
    if (mode == RFCALI_MODE_WF)
        nv_update_selfcali_wf_rx_params(NULL, &word_i, &word_q, NULL, NULL, NULL, NULL);
#endif
    RF_LOGI("[RF][RXDCOC] dc_i_p/c/n=%d/%d/%d @word_i=%d\n", dc_i_p, dc_i_c, dc_i_n, word_i);
    RF_LOGI("[RF][RXDCOC] dc_q_p/c/n=%d/%d/%d @word_q=%d\n", dc_q_p, dc_q_c, dc_q_n, word_q);
    return 0;
fail:
    return -1;
}

__STATIC int8_t rf_cali_rxrc()
{
    int64_t E0_s;
    int64_t E1;
    int8_t direction = 0;
    uint64_t delta_min;
    uint64_t delta;
    uint8_t cap;
    int8_t i;
    uint8_t mode = rf_cali.params.mode;
    P_RF_CALI_OPS cali = rf_cali.ops;

    //RF_LOGD("rf_cali_rxrc\n");
    if (cali->rxrc_init(&E0_s, &cap))
        goto fail;
    RF_LOGD("RXRC E0_s=%lld!\n", E0_s);
    if (cali->rxrc_measure(&E1, NULL))
        goto fail;
    RF_LOGD("RXRC E1=%lld!\n", E1);
    direction = (E0_s > E1) ? 0 : 1;
    delta_min = abs(E0_s - E1);

    if (direction == 0)
    {
        while (cap > 0)
        {
            --cap;
            if (cali->rxrc_measure(&E1, &cap))
                goto fail;
            RF_LOGD("RXRC decr E1=%lld cap=%d!", E1, cap);
            delta = abs(E0_s - E1);
            if (delta < delta_min)
            {
                delta_min = delta;
            }
            else
            {
                ++cap;
                break;
            }
        }
    }
    else
    {
        while (cap <= 127)
        {
            ++cap;
            if (cali->rxrc_measure(&E1, &cap))
                goto fail;
            RF_LOGD("RXRC incr E1=%lld cap=%d!", E1, cap);
            delta = abs(E0_s - E1);
            if (delta < delta_min)
            {
                delta_min = delta;
            }
            else
            {
                --cap;
                break;
            }
        }
    }
    cali->rxrc_result(cap);
#if defined(RF_SELF_CALI_FROM_NV)
    if (mode == RFCALI_MODE_WF)
        nv_update_selfcali_wf_rx_params(&cap, NULL, NULL, NULL, NULL, NULL, NULL);
#endif
    RF_LOGI("[RF][RXRC] E0/2=%lld E1=%lld @cap=%d\n", E0_s, E1, cap);

    return 0;
fail:
    return -1;
}

__STATIC int8_t calc_rxiq_matrix(int16_t *c21, int16_t *c22,
    int32_t Isq, int32_t Qsq, int32_t IxQ)
{
    int32_t g_fix;
    int32_t gx2_fix;
    int32_t thetaTmp_fix;
    int32_t thetaEst_fix;
    int32_t tmp_fix;

    if (!c21 || !c22)
        goto fail;
    if (Qsq == 0)
        goto fail;

    gx2_fix = (((uint64_t)Isq << 30) / Qsq); //Q30
    g_fix = fix_sqrt(gx2_fix); //Q15
    thetaTmp_fix = FIXED_MULT(Qsq, g_fix, 15); //Q15
    thetaEst_fix = FIXED_DIV(IxQ, thetaTmp_fix, 15); //Q15
    tmp_fix = FIXED_ONE(15) - FIXED_MULT(FIXED_MULT(FIXED_HALF(15), thetaEst_fix, 15), thetaEst_fix, 15); //Q15
    *c21 = -(thetaEst_fix >> 4); //Q11
    *c22 = FIXED_DIV(g_fix, tmp_fix, 11); //Q11
    return 0;
fail:
    return -1;
}

__STATIC int8_t calc_txiq_matrix(int16_t *c21, int16_t *c22,
    int32_t Isq, int32_t Qsq, int32_t IxQ)
{
    return calc_rxiq_matrix(c21, c22, Isq, Qsq, IxQ);
}

__STATIC int8_t rf_cali_rxiq_freq(uint16_t freq, int16_t *c21, int16_t *c22)
{
    P_RF_CALI_OPS cali = rf_cali.ops;
    int32_t Isq;
    int32_t Qsq;
    int32_t IxQ;

    cali->rxiq_init(freq);
    if (cali->rxiq_measure(&Isq, &Qsq, &IxQ))
        goto fail;

    RF_LOGD("RXIQ Isq=%d, Qsq=%d, IxQ=%d", Isq, Qsq, IxQ);
    calc_rxiq_matrix(c21, c22, Isq, Qsq, IxQ);
    RF_LOGD("RXIQ c21=%d c22=%d\n", *c21, *c22);
fail:
    return -1;
}

__STATIC int8_t rf_cali_rxiq_wf()
{
    int16_t c21_l = 0, c21_h = 0;
    int16_t c22_l = 2048, c22_h = 2048;
    P_RF_CALI_OPS cali = rf_cali.ops;

    /* Use the average results from -6M and +6M */
    rf_cali_rxiq_freq(2434, &c21_l, &c22_l);
    rf_cali_rxiq_freq(2446, &c21_h, &c22_h);
    c21_l = (c21_l + c21_h) / 2;
    c22_l = (c22_l + c22_h) / 2;
#if defined(CALI_CHECK_RESULT)
    rf_cali_check_iq_result(&c21_l, &c22_l, RX_IQ_C21_THD, RX_IQ_C22_THD);
#endif
    cali->rxiq_result(c21_l, c22_l);
#if defined(RF_SELF_CALI_FROM_NV)
    nv_update_selfcali_wf_rx_params(NULL, NULL, NULL, NULL, NULL, &c21_l, &c22_l);
#endif
    RF_LOGI("[RF][RXIQ] @c21=%d\n", c21_l);
    RF_LOGI("[RF][RXIQ] @c22=%d\n", c22_l);
    return 0;
}

__STATIC int8_t rf_cali_rxiq_bt()
{
    int16_t c21 = 0;
    int16_t c22 = 2048;
    P_RF_CALI_OPS cali = rf_cali.ops;

    /* calib at -2M : 2440M(ttg_pll) - 2442M(freq) */
    rf_cali_rxiq_freq(2442, &c21, &c22);

    cali->rxiq_result(c21, c22);
    g_bt_rxiq_comp.c21 = c21;
    g_bt_rxiq_comp.c22 = c22;
    RF_LOGI("BT RXIQ @c21=%d, @c22=%d\n", c21, c22);
    return 0;
fail:
    return -1;
}

#if defined(MFG_RF_TEST) || BOOT_BT_TXIQ_CALI_EN
__STATIC uint8_t rf_cali_txiq_get_range(int8_t pwr_level)
{
    if (pwr_level <= RF_TXIQ_LOW_PWR_MAX_DBM)
        return RF_TXIQ_PWR_RANGE_LOW;
    if (pwr_level <= RF_TXIQ_MID_PWR_MAX_DBM)
        return RF_TXIQ_PWR_RANGE_MID;
    return RF_TXIQ_PWR_RANGE_HIGH;
}
#endif

#if defined(MFG_RF_TEST) || BOOT_BT_TXIQ_CALI_EN || BOOT_BT_TXDC_CALI_EN
__STATIC int16_t TxIQEstFreqOffset(uint32_t* uPowerMeasure, uint8_t uIqFlag) //uIqFlag,0:c21,1:c22
{
    int64_t iCrossTemp[3] = { 0 };
    uint8_t pwrLen =  17;
    uint8_t offsetIdx = 8;
    int16_t iInitIQAutoCross[3];
    int16_t iEstPara = 0;
    for (int8_t idx = 0;idx < pwrLen;idx++)
    {
        iCrossTemp[2] += *(uPowerMeasure + idx);
        iCrossTemp[1] += (int64_t)(idx - offsetIdx) * (int64_t)(*(uPowerMeasure + idx));
        iCrossTemp[0] += (int64_t)((int16_t)(idx - offsetIdx) * (int16_t)(idx - offsetIdx)) * (int64_t)(*(uPowerMeasure + idx));
    }

    iInitIQAutoCross[0] = 17314;
    iInitIQAutoCross[1] = -6493;
    iInitIQAutoCross[2] = 5140;
    iCrossTemp[0] = iCrossTemp[0] >> 16;
    iCrossTemp[1] = iCrossTemp[1] >> 13;
    iCrossTemp[2] = iCrossTemp[2] >> 10;

    int64_t a;
    int64_t b;
    a = iInitIQAutoCross[0] * iCrossTemp[0] + iInitIQAutoCross[1] * iCrossTemp[2];
    b = iInitIQAutoCross[2] * iCrossTemp[1];
    if (a == 0)
        return (uIqFlag == 0) ? 0 : 2048;
    if (uIqFlag == 0)
        iEstPara = (int16_t)(((-b << 11) / a) >> 4);
    else
        iEstPara = (int16_t)(((-b << 11) / a) >> 4) + 2048;
    return iEstPara;
}
#endif

#if defined(MFG_RF_TEST) || BOOT_BT_TXIQ_CALI_EN
int8_t rf_cali_txiq(int8_t pwr_level)
{
    int16_t c21 = 0;
    int16_t c22 = 2048;
    P_RF_CALI_OPS cali = rf_cali.ops;
    uint8_t range = rf_cali_txiq_get_range(pwr_level);
    #define TXIQ_TS_DEBUG 0
#if TXIQ_TS_DEBUG
    uint32_t t_s = MEM_RD32(0x4B700120);
    uint32_t t_e = 0;
#endif
    uint32_t irr[17] = {0};
    uint8_t i = 0;
    uint8_t t = 0;

    if (!cali || !cali->env_init || !cali->env_deinit ||
        !cali->txiq_tx_init || !cali->txiq_tx_measure ||
        !cali->txiq_tx_result || !cali->txiq_tx_deinit) {
        RF_LOGW("TXIQ TTG cali ops unavailable\n");
        return -1;
    }

    cali->env_init();
    cali->txiq_tx_init(pwr_level);
    for (t = 0; t < 1; t++) {
        i = 0;
        for (c22 = 2048-256; c22 <= 2048+256; c22 += 32) {
            cali->txiq_tx_result(c21, c22, range);
            cali->txiq_tx_measure(&irr[i]);
            RF_LOGD("TXIQ c22=%d, irr[%d]=%d", c22, i, irr[i]);
            i++;
        }
        c22 = TxIQEstFreqOffset(&irr[0], 1);
        i = 0;
        for (c21 = -256; c21 <= 256; c21 += 32) {
            cali->txiq_tx_result(c21, c22, range);
            cali->txiq_tx_measure(&irr[i]);
            RF_LOGD("TXIQ c21=%d, irr[%d]=%d", c21, i, irr[i]);
            i++;
        }
        c21 = TxIQEstFreqOffset(&irr[0], 0);
    }
    cali->txiq_tx_deinit();
    cali->txiq_tx_result(c21, c22, range);
    cali->env_deinit();
#if TXIQ_TS_DEBUG
    t_e = MEM_RD32(0x4B700120);
    RF_LOGW("rf_cali_txiq time cost=%d", t_e - t_s);
#endif
    RF_LOG("[RF][TXIQ] @c21=%d\n", c21);
    RF_LOG("[RF][TXIQ] @c22=%d\n", c22);
    return 0;
}

__STATIC int8_t rf_cali_bootup_txiq(void)
{
    int8_t ret = 0;

    if (rf_cali_txiq(TXIQ_LOW_PWR_CAL_DBM) != 0)
        ret = -1;
    if (rf_cali_txiq(TXIQ_MID_PWR_CAL_DBM) != 0)
        ret = -1;
    if (rf_cali_txiq(TXIQ_HIGH_PWR_CAL_DBM) != 0)
        ret = -1;

    return ret;
}
#endif

#if BOOT_BT_TXDC_CALI_EN
#define TXDC_BOOT_CAL_DBM    8
#define TXDC_BOOT_ITER_TIMES 1
__STATIC int8_t rf_cali_txdc(int8_t pwr_level, uint8_t iter_times);

__STATIC int8_t rf_cali_bootup_txdc(void)
{
    return rf_cali_txdc(TXDC_BOOT_CAL_DBM, TXDC_BOOT_ITER_TIMES);
}
#endif

__STATIC int8_t rf_cali_txiq_fb(uint8_t fb_gain)
{
    int32_t Isq;
    int32_t Qsq;
    int32_t IxQ;
    int16_t c21 = 0;
    int16_t c22 = 2048;
    int16_t phase_err = 0;
    int16_t amp_err = 0;
    int16_t legacy_phase = 0;
    int16_t legacy_amp = 0;
    uint8_t iter_times = rf_cali.params.txiq_iter_times;
    P_RF_CALI_OPS cali = rf_cali.ops;
    uint8_t t;

    RF_LOGD("TXIQ start with fb_bq_gain=%d", fb_gain);
    cali->txiq_fb_init(0, fb_gain);
    if (cali->txiq_fb_measure(&Isq, &Qsq, &IxQ))
        goto fail;

    RF_LOGD("TXIQ feedback 1 Isq=%ld, Qsq=%ld, IxQ=%ld", Isq, Qsq, IxQ);
    calc_rxiq_matrix(&c21, &c22, Isq, Qsq, IxQ);
#if defined(CALI_CHECK_RESULT)
    rf_cali_check_iq_result(&c21, &c22, RX_IQ_C21_THD, RX_IQ_C22_THD);
#endif
    cali->txiq_fb_result(c21, c22);
    RF_LOGI("TXIQ feedback 1 comp c21=%d, c22=%d", c21, c22);
    cali->txiq_fb_deinit();
    return 0;
fail:
    cali->txiq_fb_deinit();
    return -1;
}

int8_t rf_cali_calc_delta_db(uint32_t uPower)
{
    int8_t delta_db = -1;

    for (int i = sizeof(power_db_table) / sizeof(RF_CALI_POWER_DB_TBL) - 1; i >= 0; i--) {
        if (uPower >= power_db_table[i].pwr) {
            delta_db = power_db_table[i].db;
            break;
        }
    }
    return delta_db;
}

int8_t rf_cali_self_adj_gain(int8_t pwr_idx)
{
    P_RF_CALI_OPS cali = rf_cali.ops;
    complexint16 *iFbSignalVec = (complexint16 *)CALI_MEM_START_ADDR;
    uint8_t dump_finished = 0;
    uint8_t meas_time = 0;
    uint8_t power_violation = 0;
    uint32_t uPower = 0;
    int8_t delta_db = 0;

    memset(iFbSignalVec, 0, 4096*4);
    cali->txdpd_measure(pwr_idx);
    cali->txdcdpd_toggle_mixen(1);
    while(!dump_finished || power_violation) {
        cali->txdpd_measure(pwr_idx);
        //RF_LOGI("last feedback sample 0x%x\n", iFbSignalVec[4095]);
        dump_finished = (((uint32_t *)iFbSignalVec)[4095] >> 31) & 0x1;
        if (dump_finished) {
            uPower = wf_cali_read_hw_power();
            power_violation = (uPower > POWER_MEASURE_THRESHOLD_HIGH) || (uPower < POWER_MEASURE_THRESHOLD_LOW) ? 1 : 0;
            if (!power_violation)
                break;
            delta_db = rf_cali_calc_delta_db(uPower);
            //RF_LOGI("pwr_idx=%d, delta_db=%d, uPower=%d\n", pwr_idx, delta_db, uPower);
            cali->txdpd_adjust_gain(-delta_db);
        }
        meas_time++;
        if (meas_time > POWER_MEASURE_TIMES)
            break;
    }
    if (power_violation || meas_time > POWER_MEASURE_TIMES) {
        RF_LOGW("target %d measure(%d) power(%u) violation from range [%u, %u]\n", pwr_idx, meas_time, uPower, POWER_MEASURE_THRESHOLD_LOW, POWER_MEASURE_THRESHOLD_HIGH);
        return -1;
    }
    RF_LOGI("final pwr_idx=%d, power=%d, meas_time=%d\n", pwr_idx, uPower, meas_time);
    return 0;
}

__STATIC void rf_cali_txdpd_print_para(uint8_t tbl_idx, int8_t pwr_idx, complexint16 *cParaEst)
{
        char msg[200], *p_msg=&msg[0];
        uint32_t msg_len = sprintf(p_msg, "[RF][DPD] table %d pwr %d @dpd_param={", tbl_idx, pwr_idx);
        p_msg += msg_len;
        for (uint32_t i = 0; i < MAX_PARALEN; i++)
        {
            msg_len = sprintf(p_msg, "{%d,%d},", cParaEst[i].re, cParaEst[i].im);
            p_msg += msg_len;
        }
        p_msg--;
        sprintf(p_msg, "}\n");
        RF_LOGI("%s", msg);
}

__STATIC int8_t rf_cali_txdpd_one(uint8_t tbl_idx, int8_t pwr_idx, uint8_t iter_times, complexint16 *mix_off_dc, int8_t pwr_idx_dc, int8_t pwr_idx_iq, complexint16* dpd_para_est)
{
    uint8_t t;
    uint8_t uTimeEstStartTx = 0;
    uint8_t uTimeEstStartFb = 0;
    uint16_t uTimeEstWinLen = 4000;
    uint8_t uTimeEstLen = 9;
    int16_t iIntDelay = 0;
    int16_t iFracDelay = 0;
    complexint16 cFbGain = {0};
    complexint16 mix_on_dc = {0};
    complexint16 pre_comp_dc = {SIGN(NEW_DFE->REG_TPC_CTRL_DCCOMP_I0.bit.CFG_TPC_DCCOMP_I_0, 12), SIGN(NEW_DFE->REG_TPC_CTRL_DCCOMP_Q0.bit.CFG_TPC_DCCOMP_Q_0, 12)};
    complexint16 cur_comp_dc = {0};
    uint16_t uGainOffset = 2048;//2368;
    int16_t uGainOffsetDiv = 2048;//1771;
    complexint16 cParaEst[MAX_PARALEN] = {0};
    complexint16 cLegcyPara[MAX_PARALEN] = {0};
    P_RF_CALI_OPS cali = rf_cali.ops;
    complexint16 *iTxSignalVec = (complexint16 *)(&ro_iTxSignalVec[0]);
    complexint16 *iFbSignalVec = (complexint16 *)CALI_MEM_START_ADDR;
    int16_t c21 = 0;
    int16_t c22 = 2048;
    int16_t leg_c21 = SIGN(NEW_DFE->REG_TPC_CTRL_IQCOMP_I0.bit.CFG_TPC_IQCOMP_I_0, 12);
    int16_t leg_c22 = NEW_DFE->REG_TPC_CTRL_IQCOMP_Q0.bit.CFG_TPC_IQCOMP_Q_0;
    uint8_t dump_finished = 0;
    uint8_t meas_time = 0;
    uint8_t power_violation = 0;
    complexint32 mix_on_dc_luna = {0};
    int8_t dpd_res;
    uint8_t dpd_itr = 0;

#if 0 //TODO: DPD cLegcyPara from registers
    cali->txdpd_get_result(tbl_idx, (void *)&cLegcyPara[0]);
    for (uint8_t i = 0; i < MAX_PARALEN; i++) {
        cLegcyPara[i].re = SIGN(cLegcyPara[i].re, 14);
        cLegcyPara[i].im = SIGN(cLegcyPara[i].im, 14);
    }
    rf_cali_txdpd_print_para(tbl_idx, pwr_idx, cLegcyPara);
#endif
    if (pwr_idx_dc == pwr_idx) {
        for (t = 0; t < 4; t++) {
            complexint16 mix_off_tmpdc = {0};

            cali->txdcdpd_toggle_mixen(0);
            cali->txdpd_measure(pwr_idx_dc);
            /* hardware 128 samples estimate */
            mix_off_dc->re += SIGN(NEW_DFE->REG_RXDC_CFG.bit.RX_DC_EST_DATA_I, 12);
            mix_off_dc->im += SIGN(NEW_DFE->REG_RXDC_CFG.bit.RX_DC_EST_DATA_Q, 12);
        }
        mix_off_dc->re = mix_off_dc->re >> 2;
        mix_off_dc->im = mix_off_dc->im >> 2;
        //RF_LOGD("mix_off_dc re=%d, im=%d", mix_off_dc->re, mix_off_dc->im);
    }
    //RF_LOGI("TXDPD cali table %d pwr %d =========================\n", tbl_idx, pwr_idx);
    cali->txdcdpd_toggle_mixen(1);
    for (t = 0; t < iter_times; t++) {
        dump_finished = 0;
        meas_time = 0;
        while(!dump_finished) {
            cali->txdpd_measure(pwr_idx);
            //RF_LOGD("last feedback sample 0x%x\n", iFbSignalVec[4095]);
            dump_finished = (((uint32_t *)iFbSignalVec)[4095] >> 31) & 0x1;
            if (dump_finished) {
                for (int i = 0; i < 4096; i++)
                {
                    iFbSignalVec[i].re = SIGN(iFbSignalVec[i].re & 0x0FFF, 12);
                    iFbSignalVec[i].im = SIGN(iFbSignalVec[i].im & 0x0FFF, 12);
                }
                CalculateDcEst(iFbSignalVec, &mix_on_dc);
                break;
            }
            meas_time++;
            if (meas_time > 10)
                goto fail_measure;
        }
        CalculateTimeEst(iTxSignalVec, iFbSignalVec, uTimeEstStartTx, uTimeEstStartFb, uTimeEstWinLen, uTimeEstLen, &iIntDelay, &iFracDelay);
        FbCompTime(iFbSignalVec, iFracDelay);
        CalculateGainEst(iTxSignalVec, iFbSignalVec + iIntDelay, 0 , 4000, &cFbGain);
        RF_LOGD("[iter %d]rest dc.re=%d,im=%d iIntDelay=%d, iFracDelay=%d, cFbGain re=%d im=%d\n",
            t, mix_on_dc.re, mix_on_dc.im, iIntDelay, iFracDelay, cFbGain.re, cFbGain.im);
        FbCompGain(iFbSignalVec, cFbGain);
        if (pwr_idx_dc == pwr_idx) {
            /* hardware 128 samples estimate */
            mix_on_dc.re = SIGN(NEW_DFE->REG_RXDC_CFG.bit.RX_DC_EST_DATA_I, 12);
            mix_on_dc.im = SIGN(NEW_DFE->REG_RXDC_CFG.bit.RX_DC_EST_DATA_Q, 12);
            CalculateTxDcEst(&mix_on_dc, &pre_comp_dc, mix_off_dc, &cFbGain, &cur_comp_dc, t);
            //RF_LOGD("mix_off_dc->re=%d, mix_off_dc->im=%d, mix_on_dc.re=%d, mix_on_dc.im=%d, cur_comp_dc.re=%d, cur_comp_dc.im=%d\n",
            //    mix_off_dc->re, mix_off_dc->im, mix_on_dc.re, mix_on_dc.im, cur_comp_dc.re, cur_comp_dc.im);
        #if defined(CALI_CHECK_RESULT)
            if (t == iter_times - 1) {
                if (rf_cali_check_dc_result(cur_comp_dc.re, cur_comp_dc.im, TX_DC_THD, TX_DC_THD)) {
                    RF_LOGW("TXDC abort since cur_comp_dc.re(%d) cur_comp_dc.im(%d) out of range\n", cur_comp_dc.re, cur_comp_dc.im);
                    cur_comp_dc.re = 0;
                    cur_comp_dc.im = 0;
                }
            }
        #endif
            cali->txdc_result(&cur_comp_dc, 0);
        #if defined(RF_SELF_CALI_FROM_NV)
            nv_update_selfcali_wf_tx_params(&cur_comp_dc.re, &cur_comp_dc.im, NULL, NULL);
        #endif
            RF_LOGI("[RF][TXDC] @dc_i=%d\n", cur_comp_dc.re);
            RF_LOGI("[RF][TXDC] @dc_q=%d\n", cur_comp_dc.im);
            memcpy(&pre_comp_dc, &cur_comp_dc, sizeof(complexint16));
        }
        if (pwr_idx_iq == pwr_idx) {
            TxIqEst(iFbSignalVec, iIntDelay, &c21, &c22);
            c21 = (int16_t)(((int32_t)c21 * (int32_t)uDcLamda[0]) >> 11) + (leg_c21>>1);
            c22 = (int16_t)(((int32_t)c22 * (int32_t)leg_c22) >> 11);
            #if defined(CALI_CHECK_RESULT)
            if (t == iter_times - 1) {
                rf_cali_check_iq_result(&c21, &c22, TX_IQ_C21_THD, TX_IQ_C22_THD);
            }
            #endif
            cali->txiq_tx_result(c21, c22, RF_TXIQ_PWR_RANGE_ALL);
            #if defined(RF_SELF_CALI_FROM_NV)
            nv_update_selfcali_wf_tx_params(NULL, NULL, &c21, &c22);
            #endif
            leg_c21 = c21;
            leg_c22 = c22;
            RF_LOGI("[RF][TXIQ] @c21=%d\n", c21);
            RF_LOGI("[RF][TXIQ] @c22=%d\n", c22);
        }
        CalculateDpdPara(iTxSignalVec, iFbSignalVec + iIntDelay, MAX_ORDER, MAX_MEMORY, cLegcyPara, cParaEst, 4080, dpd_itr, uGainOffsetDiv);
        #if defined(CALI_CHECK_RESULT)
        dpd_res = rf_cali_check_dpd_result(cParaEst);
        if (dpd_res) {
            RF_LOGW("TXDPD abort since cParaEst out of range, use default para!\n");
            for (int i = 0; i < MAX_PARALEN; i++) {
                cParaEst[i].re = 0;
                cParaEst[i].im = 0;
            }
            cParaEst[0].re = 512;
        }
        else {
            dpd_itr++;
            memcpy(cLegcyPara, cParaEst, MAX_PARALEN*sizeof(int32_t));
        }
        #endif
        cali->txdpd_result(tbl_idx, (void *)&cParaEst[0]);
        rf_cali_txdpd_print_para(tbl_idx, pwr_idx, cParaEst);
        RF_LOGI("dpd_itr=%d\n", dpd_itr);
    }

    if (dpd_para_est)
        memcpy(dpd_para_est, cParaEst, 15*sizeof(int32_t));
    return 0;

fail_measure:
    return -1;
}

#if DPD_LUNA
#if DPD_LUNA_DEBUG
__STATIC void rf_cali_txdpd_calc_verify(complexint16* iTxSignalVec, complexint16* iFbSignalVec, int8_t pwr_idx, int8_t pwr_idx_dc, int8_t pwr_idx_iq, uint8_t tbl_idx, uint8_t dpd_itr, uint8_t iter_times, uint8_t t, complexint16 *mix_off_dc, complexint16 *pre_comp_dc, int16_t leg_c21, int16_t leg_c22)
{

    uint8_t uTimeEstStartTx = 0;
    uint8_t uTimeEstStartFb = 0;
    uint16_t uTimeEstWinLen = 4000;
    uint8_t uTimeEstLen = 9;
    int16_t iIntDelayR = 0;
    int16_t iFracDelayR = 0;

    complexint16 cFbGainR = {0};
    complexint16 mix_on_dc = {0};
    complexint16 cParaEst[MAX_PARALEN] = {0};
    static complexint16 cLegcyPara[MAX_PARALEN] = {0};
    uint16_t uGainOffset = 2048;//2368;
    int16_t uGainOffsetDiv = 2048;//1771;

    static complexint16 cur_comp_dc = {0};
    static int16_t c21 = 0;
    static int16_t c22 = 2048;

    P_RF_CALI_OPS cali = rf_cali.ops;


    for (int i = 0; i < 4096; i++)
    {
        iFbSignalVec[i].re = SIGN(iFbSignalVec[i].re & 0x0FFF, 12);
        iFbSignalVec[i].im = SIGN(iFbSignalVec[i].im & 0x0FFF, 12);
    }
    CalculateDcEst(iFbSignalVec, &mix_on_dc);

    CalculateTimeEst(iTxSignalVec, iFbSignalVec, uTimeEstStartTx, uTimeEstStartFb, uTimeEstWinLen, uTimeEstLen, &iIntDelayR, &iFracDelayR);
    RF_LOGD("[Verify] iIntDelayR=%d, iFracDelayR=%d\n", iIntDelayR, iFracDelayR);

    FbCompTime(iFbSignalVec, iFracDelayR);

    CalculateGainEst(iTxSignalVec, iFbSignalVec + iIntDelayR, 0 , 4000, &cFbGainR);
    RF_LOGI("[Verify] cFbGainR[0]=%d, cFbGainR[0]=%d\n", cFbGainR.re, cFbGainR.im);
    RF_LOGD("[Verify] rest dc.re=%d,im=%d iIntDelay=%d, iFracDelay=%d, cFbGain re=%d im=%d\n",
        mix_on_dc.re, mix_on_dc.im, iIntDelayR, iFracDelayR, cFbGainR.re, cFbGainR.im);
    FbCompGain(iFbSignalVec, cFbGainR);

    if (pwr_idx_dc == pwr_idx) {
        /* hardware 128 samples estimate */
        mix_on_dc.re = SIGN(NEW_DFE->REG_RXDC_CFG.bit.RX_DC_EST_DATA_I, 12);
        mix_on_dc.im = SIGN(NEW_DFE->REG_RXDC_CFG.bit.RX_DC_EST_DATA_Q, 12);
        CalculateTxDcEst(&mix_on_dc, pre_comp_dc, mix_off_dc, &cFbGainR, &cur_comp_dc, t);
        //RF_LOGD("mix_off_dc->re=%d, mix_off_dc->im=%d, mix_on_dc.re=%d, mix_on_dc.im=%d, cur_comp_dc.re=%d, cur_comp_dc.im=%d\n",
        //	  mix_off_dc->re, mix_off_dc->im, mix_on_dc.re, mix_on_dc.im, cur_comp_dc.re, cur_comp_dc.im);
        #if defined(CALI_CHECK_RESULT)
        if (t == iter_times - 1) {
            if (rf_cali_check_dc_result(cur_comp_dc.re, cur_comp_dc.im, TX_DC_THD, TX_DC_THD)) {
                RF_LOGW("TXDC abort since cur_comp_dc.re(%d) cur_comp_dc.im(%d) out of range\n", cur_comp_dc.re, cur_comp_dc.im);
                cur_comp_dc.re = 0;
                cur_comp_dc.im = 0;
            }
        }
        #endif
        cali->txdc_result(&cur_comp_dc, 0);
        RF_LOGI("[Verify][TXDC] @dc_i=%d dc_q=%d\n", cur_comp_dc.re, cur_comp_dc.im);
    }
    if (pwr_idx_iq == pwr_idx) {
        TxIqEst(iFbSignalVec,iIntDelayR, &c21, &c22);
        c21 = (int16_t)(((int32_t)c21 * (int32_t)uDcLamda[0]) >> 11) + (leg_c21>>1);
        c22 = (int16_t)(((int32_t)c22 * (int32_t)leg_c22) >> 11);
        #if defined(CALI_CHECK_RESULT)
        if (t == iter_times - 1) {
            rf_cali_check_iq_result(&c21, &c22, TX_IQ_C21_THD, TX_IQ_C22_THD);
        }
        #endif
        cali->txiq_tx_result(c21, c22, RF_TXIQ_PWR_RANGE_ALL);
        RF_LOGI("[Verify][TXIQ] @c21=%d c22=%d\n", c21, c22);
    }
    CalculateDpdPara(iTxSignalVec, iFbSignalVec + iIntDelayR, MAX_ORDER, MAX_MEMORY, cLegcyPara, cParaEst, 4080, dpd_itr, uGainOffsetDiv);
    rf_cali_txdpd_print_para(tbl_idx, pwr_idx, cParaEst);
	memcpy(cLegcyPara, cParaEst, MAX_PARALEN*sizeof(int32_t));

}
#endif /* DPD_LUNA_DEBUG */
__STATIC int8_t rf_cali_txdpd_one_luna(uint8_t tbl_idx, int8_t pwr_idx, uint8_t iter_times, complexint16 *mix_off_dc, int8_t pwr_idx_dc, int8_t pwr_idx_iq, complexint16* dpd_para_est)
{
    uint8_t t;
    complexint16 cFbGain = {0};
    complexint16 mix_on_dc = {0};
    complexint16 pre_comp_dc = {SIGN(NEW_DFE->REG_TPC_CTRL_DCCOMP_I0.bit.CFG_TPC_DCCOMP_I_0, 12), SIGN(NEW_DFE->REG_TPC_CTRL_DCCOMP_Q0.bit.CFG_TPC_DCCOMP_Q_0, 12)};
    complexint16 cur_comp_dc = {0};
    complexint16 cParaEst[MAX_PARALEN] = {0};
    complexint16 cLegcyPara[MAX_PARALEN] = {0};
    P_RF_CALI_OPS cali = rf_cali.ops;
    complexint16 *iTxSignalVec = (complexint16 *)(&ro_iTxSignalVec[0]);
    complexint16 *iFbSignalVec = (complexint16 *)CALI_MEM_START_ADDR;
    int16_t c21 = 0;
    int16_t c22 = 2048;
    int16_t leg_c21 = SIGN(NEW_DFE->REG_TPC_CTRL_IQCOMP_I0.bit.CFG_TPC_IQCOMP_I_0, 12);
    int16_t leg_c22 = NEW_DFE->REG_TPC_CTRL_IQCOMP_Q0.bit.CFG_TPC_IQCOMP_Q_0;
    uint8_t dump_finished = 0;
    uint8_t meas_time = 0;
    uint8_t power_violation = 0;
    int8_t dpd_res;
    uint8_t dpd_itr = 0;

    if (pwr_idx_dc == pwr_idx) {
        for (t = 0; t < 4; t++) {
            complexint16 mix_off_tmpdc = {0};

            cali->txdcdpd_toggle_mixen(0);
            cali->txdpd_measure(pwr_idx_dc);
            /* hardware 128 samples estimate */
            mix_off_dc->re += SIGN(NEW_DFE->REG_RXDC_CFG.bit.RX_DC_EST_DATA_I, 12);
            mix_off_dc->im += SIGN(NEW_DFE->REG_RXDC_CFG.bit.RX_DC_EST_DATA_Q, 12);
        }
        mix_off_dc->re = mix_off_dc->re >> 2;
        mix_off_dc->im = mix_off_dc->im >> 2;
        //RF_LOGD("mix_off_dc re=%d, im=%d", mix_off_dc->re, mix_off_dc->im);
    }
    //RF_LOGI("TXDPD cali table %d pwr %d =========================\n", tbl_idx, pwr_idx);
    cali->txdcdpd_toggle_mixen(1);
    for (t = 0; t < iter_times; t++) {
        dump_finished = 0;
        meas_time = 0;
        while(!dump_finished) {
            cali->txdpd_measure(pwr_idx);
            RF_LOGD("last feedback sample 0x%x\n", iFbSignalVec[4095]);
            dump_finished = (((uint32_t *)iFbSignalVec)[4095] >> 31) & 0x1;
            if (dump_finished)
                break;

            meas_time++;
            if (meas_time > 10)
                goto fail_measure;
        }
        luna_dpd_calc(iTxSignalVec, iFbSignalVec, &cFbGain, &c21, &c22, cLegcyPara, cParaEst, pwr_idx, pwr_idx_iq, MAX_ORDER, MAX_MEMORY, dpd_itr, t);
        #if DPD_LUNA_DEBUG
        RF_LOGI("cFbGain[0]=%d, cFbGain=%d\n", cFbGain.re, cFbGain.im);
		rf_cali_txdpd_calc_verify(iTxSignalVec, iFbSignalVec, pwr_idx, pwr_idx_dc, pwr_idx_iq, tbl_idx, dpd_itr, iter_times, t, mix_off_dc, &pre_comp_dc, leg_c21,leg_c22);
        #endif
        if (pwr_idx_dc == pwr_idx) {
            /* hardware 128 samples estimate */
            mix_on_dc.re = SIGN(NEW_DFE->REG_RXDC_CFG.bit.RX_DC_EST_DATA_I, 12);
            mix_on_dc.im = SIGN(NEW_DFE->REG_RXDC_CFG.bit.RX_DC_EST_DATA_Q, 12);
            CalculateTxDcEst(&mix_on_dc, &pre_comp_dc, mix_off_dc, &cFbGain, &cur_comp_dc, t);
            //RF_LOGD("mix_off_dc->re=%d, mix_off_dc->im=%d, mix_on_dc.re=%d, mix_on_dc.im=%d, cur_comp_dc.re=%d, cur_comp_dc.im=%d\n",
            //    mix_off_dc->re, mix_off_dc->im, mix_on_dc.re, mix_on_dc.im, cur_comp_dc.re, cur_comp_dc.im);
            #if defined(CALI_CHECK_RESULT)
            if (t == iter_times - 1) {
                if (rf_cali_check_dc_result(cur_comp_dc.re, cur_comp_dc.im, TX_DC_THD, TX_DC_THD)) {
                    RF_LOGW("TXDC abort since cur_comp_dc.re(%d) cur_comp_dc.im(%d) out of range\n", cur_comp_dc.re, cur_comp_dc.im);
                    cur_comp_dc.re = 0;
                    cur_comp_dc.im = 0;
                }
            }
            #endif
            cali->txdc_result(&cur_comp_dc, 0);
            #if defined(RF_SELF_CALI_FROM_NV)
            nv_update_selfcali_wf_tx_params(&cur_comp_dc.re, &cur_comp_dc.im, NULL, NULL);
            #endif
            RF_LOGI("[RF][TXDC] @dc_i=%d dc_q=%d\n", cur_comp_dc.re, cur_comp_dc.im);
            memcpy(&pre_comp_dc, &cur_comp_dc, sizeof(complexint16));
        }

        if (pwr_idx_iq == pwr_idx) {
            //TxIqEstLuna(iIntDelay, &c21, &c22);
            c21 = (int16_t)(((int32_t)c21 * (int32_t)uDcLamda[0]) >> 11) + (leg_c21>>1);
            c22 = (int16_t)(((int32_t)c22 * (int32_t)leg_c22) >> 11);
            #if defined(CALI_CHECK_RESULT)
            if (t == iter_times - 1) {
                rf_cali_check_iq_result(&c21, &c22, TX_IQ_C21_THD, TX_IQ_C22_THD);
            }
            #endif
            cali->txiq_tx_result(c21, c22, RF_TXIQ_PWR_RANGE_ALL);
            #if defined(RF_SELF_CALI_FROM_NV)
            nv_update_selfcali_wf_tx_params(NULL, NULL, &c21, &c22);
            #endif
            leg_c21 = c21;
            leg_c22 = c22;
            RF_LOGI("[RF][TXIQ] @c21=%d c22=%d\n", c21, c22);
        }

    #if defined(CALI_CHECK_RESULT)
        dpd_res = rf_cali_check_dpd_result(cParaEst);
        if (dpd_res) {
            RF_LOGW("TXDPD abort since cParaEst out of range, use default para!\n");
            for (int i = 0; i < MAX_PARALEN; i++) {
                cParaEst[i].re = 0;
                cParaEst[i].im = 0;
            }
            cParaEst[0].re = 512;
        }
        else {
            dpd_itr++;
            memcpy(cLegcyPara, cParaEst, MAX_PARALEN*sizeof(int32_t));
        }
    #endif
        cali->txdpd_result(tbl_idx, (void *)&cParaEst[0]);
        rf_cali_txdpd_print_para(tbl_idx, pwr_idx, cParaEst);
        RF_LOGI("dpd_itr=%d\n", dpd_itr);
    }

    if (dpd_para_est)
        memcpy(dpd_para_est, cParaEst, 15*sizeof(int32_t));
    return 0;

fail_measure:
    return -1;
}
#endif /* DPD_LUNA */

#if defined(MFG_RF_TEST) || BOOT_BT_TXDC_CALI_EN
#define RF_TXDC_SWEEP_POINT_NUM 17
#define RF_TXDC_SWEEP_STEP      32
#define RF_TXDC_SWEEP_MIN       (-256)
#define RF_TXDC_SWEEP_MAX       256
#define RF_TXDC_POWER_SHIFT     13
#define RF_TXDC_GAIN_MIN        0
#define RF_TXDC_GAIN_MAX        15
#define RF_TXDC_EST_DATA_W      12
#define RF_TXDC_EST_LEN_POWER   12
/* 2 * (12-bit signed magnitude) + I/Q sum + 4096 samples = 2^35. */
#define RF_TXDC_ENERGY_0DBFS    (1ULL << (2 * (RF_TXDC_EST_DATA_W - 1) + 1 + RF_TXDC_EST_LEN_POWER))
/* Use the binary power approximation: 6 dB is a factor of four. */
#define RF_TXDC_ENERGY_TARGET   (RF_TXDC_ENERGY_0DBFS >> 4) /* -12 dBFS */
#define RF_TXDC_ENERGY_MIN      (RF_TXDC_ENERGY_0DBFS >> 6) /* -18 dBFS */
#define RF_TXDC_ENERGY_MAX      (RF_TXDC_ENERGY_0DBFS >> 2) /* -6 dBFS */

typedef struct {
    uint32_t i2_h;
    uint32_t i2_l;
    uint32_t q2_h;
    uint32_t q2_l;
    uint64_t energy;
} RF_TXDC_ENERGY;

static int8_t rf_cali_txdc_fit(uint32_t *power, int16_t *candidate)
{
    uint32_t minimum = power[0];
    uint32_t maximum = power[0];
    uint32_t range;
    uint32_t pwr0[RF_TXDC_SWEEP_POINT_NUM];
    int64_t curvature = 0;
    int64_t cross = 0;
    int16_t fitted;

    for (uint8_t index = 1; index < RF_TXDC_SWEEP_POINT_NUM; index++) {
        if (power[index] < minimum) {
            minimum = power[index];
        }

        if (power[index] > maximum) {
            maximum = power[index];
        }
    }

    range = maximum - minimum;
    if (range == 0) {
        return -1;
    }

    /* Remove the common estimator floor before fitting the curve. */
    for (uint8_t index = 0; index < RF_TXDC_SWEEP_POINT_NUM; index++) {
        int32_t x = (int32_t)index - 8;

        pwr0[index] = power[index] - minimum;
        curvature += (int64_t)(x * x - 24) * pwr0[index];
        cross += (int64_t)x * pwr0[index];
    }

    /* Reject weak or concave curves and vertices outside the sweep. */
    if (curvature <= 0 ||
        64 * curvature < 969 * (int64_t)range ||
        304 * cross <= -256 * curvature ||
        304 * cross >= 256 * curvature) {
        return -1;
    }

    fitted = TxIQEstFreqOffset(pwr0, 0);
    if (fitted <= RF_TXDC_SWEEP_MIN || fitted >= RF_TXDC_SWEEP_MAX) {
        return -1;
    }

    *candidate = fitted;
    return 0;
}

__STATIC int8_t rf_cali_txdc_measure_power(uint32_t *power)
{
    int32_t dc_i = 0;
    int32_t dc_q = 0;
    uint64_t raw_power;
    P_RF_CALI_OPS cali = rf_cali.ops;

    if (!power) {
        return -1;
    }

    if (cali->txdc_tx_measure(&dc_i, &dc_q)) {
        return -1;
    }

    raw_power = (uint64_t)((int64_t)dc_i * dc_i) +
                (uint64_t)((int64_t)dc_q * dc_q);
    if (raw_power > ((uint64_t)UINT32_MAX << RF_TXDC_POWER_SHIFT)) {
        return -1;
    }

    *power = (uint32_t)(raw_power >> RF_TXDC_POWER_SHIFT);
    return 0;
}

static int8_t rf_cali_txdc_read_energy(RF_TXDC_ENERGY *result)
{
    uint64_t i2;
    uint64_t q2;

    if (!result) {
        return -1;
    }

    result->i2_h = NEW_DFE->REG_EST_RESULT_I2_H_RPT.bit.DFE_EST_I2_H_RPT;
    result->i2_l = NEW_DFE->REG_EST_RESULT_I2_L_RPT.bit.DFE_EST_I2_L_RPT;
    result->q2_h = NEW_DFE->REG_EST_RESULT_Q2_H_RPT.bit.DFE_EST_Q2_H_RPT;
    result->q2_l = NEW_DFE->REG_EST_RESULT_Q2_L_RPT.bit.DFE_EST_Q2_L_RPT;

    i2 = ((uint64_t)result->i2_h << 32) | result->i2_l;
    q2 = ((uint64_t)result->q2_h << 32) | result->q2_l;
    if (UINT64_MAX - i2 < q2) {
        return -1;
    }

    result->energy = i2 + q2;
    return 0;
}

static int8_t rf_cali_txdc_measure_endpoint(const complexint16 *trial,
                                            RF_TXDC_ENERGY *energy)
{
    int32_t dc_i;
    int32_t dc_q;
    P_RF_CALI_OPS cali = rf_cali.ops;

    if (!trial || !energy) {
        return -1;
    }

    if (cali->txdc_result((void *)trial, RF_TXDC_PWR_RANGE_ALL) ||
        cali->txdc_tx_measure(&dc_i, &dc_q)) {
        return -1;
    }

    return rf_cali_txdc_read_energy(energy);
}

static int8_t rf_cali_txdc_set_abb_gain(uint8_t gain)
{
    if (gain > RF_TXDC_GAIN_MAX) {
        return -1;
    }

    RFIF->REG_RX_LOGIC52.bit.REG_RF_RX_ABB_1ST_GC_WF_0 = gain;
    RFIF->REG_RX_LOGIC52.bit.RF_RX_ABB_1ST_GC_WF_FORCE = 1;
    if (RFIF->REG_RX_LOGIC52.bit.REG_RF_RX_ABB_1ST_GC_WF_0 != gain) {
        return -1;
    }

    return 0;
}

static int8_t rf_cali_txdc_scan_abb_gain(uint8_t *sel_gain,
                                         uint64_t *sel_en)
{
    const int16_t endpoint_codes[] = {
        RF_TXDC_SWEEP_MIN,
        RF_TXDC_SWEEP_MAX,
    };
    uint64_t best_delta = UINT64_MAX;
    uint8_t best_gain = 0;
    uint64_t best_energy = 0;
    uint8_t valid_cnt = 0;

    if (!sel_gain || !sel_en) {
        return -1;
    }

    for (uint8_t gain = RF_TXDC_GAIN_MIN;
         gain <= RF_TXDC_GAIN_MAX;
         gain++) {
        uint64_t max_en = 0;

        if (rf_cali_txdc_set_abb_gain(gain)) {
            return -1;
        }

        for (uint8_t index = 0; index < ARRAY_SIZE(endpoint_codes); index++) {
            complexint16 trial = {
                endpoint_codes[index],
                0,
            };
            RF_TXDC_ENERGY energy;

            if (rf_cali_txdc_measure_endpoint(&trial, &energy)) {
                return -1;
            }

            RF_LOGD("TXDC_GAIN_POINT gain=%u comp=%d i2_h=0x%02x i2_l=0x%08x "
                    "q2_h=0x%02x q2_l=0x%08x energy_hi=0x%08x "
                    "energy_lo=0x%08x",
                 gain,
                 endpoint_codes[index],
                 energy.i2_h,
                 (uint32_t)energy.i2_l,
                 energy.q2_h,
                 (uint32_t)energy.q2_l,
                 (uint32_t)(energy.energy >> 32),
                 (uint32_t)energy.energy);

            if (energy.energy > max_en) {
                max_en = energy.energy;
            }
        }

        {
            uint64_t delta = max_en > RF_TXDC_ENERGY_TARGET ?
                             max_en - RF_TXDC_ENERGY_TARGET :
                             RF_TXDC_ENERGY_TARGET - max_en;

            RF_LOGD("TXDC_GAIN_SUMMARY gain=%u max_energy_hi=0x%08x "
                    "max_energy_lo=0x%08x target_hi=0x%08x "
                    "target_lo=0x%08x delta_hi=0x%08x delta_lo=0x%08x",
                 gain,
                 (uint32_t)(max_en >> 32),
                 (uint32_t)max_en,
                 (uint32_t)(RF_TXDC_ENERGY_TARGET >> 32),
                 (uint32_t)RF_TXDC_ENERGY_TARGET,
                 (uint32_t)(delta >> 32),
                 (uint32_t)delta);

            if (delta < best_delta) {
                best_delta = delta;
                best_gain = gain;
                best_energy = max_en;
            }

            if (max_en >= RF_TXDC_ENERGY_MIN &&
                max_en <= RF_TXDC_ENERGY_MAX) {
                valid_cnt++;
            }
        }
    }

    if (rf_cali_txdc_set_abb_gain(best_gain)) {
        return -1;
    }

    RF_LOGI("TXDC_GAIN_SELECTED gain=%u max_energy_hi=0x%08x "
            "max_energy_lo=0x%08x fullscale_hi=0x%08x "
            "fullscale_lo=0x%08x target_hi=0x%08x target_lo=0x%08x "
            "min_hi=0x%08x min_lo=0x%08x max_hi=0x%08x max_lo=0x%08x",
         best_gain,
         (uint32_t)(best_energy >> 32),
         (uint32_t)best_energy,
         (uint32_t)(RF_TXDC_ENERGY_0DBFS >> 32),
         (uint32_t)RF_TXDC_ENERGY_0DBFS,
         (uint32_t)(RF_TXDC_ENERGY_TARGET >> 32),
         (uint32_t)RF_TXDC_ENERGY_TARGET,
         (uint32_t)(RF_TXDC_ENERGY_MIN >> 32),
         (uint32_t)RF_TXDC_ENERGY_MIN,
         (uint32_t)(RF_TXDC_ENERGY_MAX >> 32),
         (uint32_t)RF_TXDC_ENERGY_MAX);

    *sel_gain = best_gain;
    *sel_en = best_energy;
    RF_LOGI("TXDC_GAIN_WINDOW valid_gains=%u selected_gain=%u "
            "selected_energy_hi=0x%08x selected_energy_lo=0x%08x "
            "min_hi=0x%08x min_lo=0x%08x max_hi=0x%08x max_lo=0x%08x",
         valid_cnt,
         best_gain,
         (uint32_t)(best_energy >> 32),
         (uint32_t)best_energy,
         (uint32_t)(RF_TXDC_ENERGY_MIN >> 32),
         (uint32_t)RF_TXDC_ENERGY_MIN,
         (uint32_t)(RF_TXDC_ENERGY_MAX >> 32),
         (uint32_t)RF_TXDC_ENERGY_MAX);
    if (best_energy < RF_TXDC_ENERGY_MIN ||
        best_energy > RF_TXDC_ENERGY_MAX) {
        RF_LOGW("TXDC_GAIN_GATE status=reject reason=%s gain=%u "
                "energy_hi=0x%08x energy_lo=0x%08x",
             valid_cnt == 0 ? "no_valid_gain_window" :
                                        "selected_gain_out_of_window",
             best_gain,
             (uint32_t)(best_energy >> 32),
             (uint32_t)best_energy);
        return -1;
    }

    RF_LOGI("TXDC_GAIN_GATE status=accept gain=%u energy_hi=0x%08x "
            "energy_lo=0x%08x",
         best_gain,
         (uint32_t)(best_energy >> 32),
         (uint32_t)best_energy);
    return 0;
}

__STATIC int8_t rf_cali_txdc_sweep_axis(complexint16 *dc_comp,
                                        uint8_t sweep_i)
{
    uint32_t power[RF_TXDC_SWEEP_POINT_NUM];
    uint8_t idx = 0;
    int16_t candidate;
    P_RF_CALI_OPS cali = rf_cali.ops;

    for (int16_t comp = RF_TXDC_SWEEP_MIN;
         comp <= RF_TXDC_SWEEP_MAX;
         comp += RF_TXDC_SWEEP_STEP) {
        complexint16 trial = *dc_comp;

        if (sweep_i) {
            trial.re = comp;
        }
        else {
            trial.im = comp;
        }

        if (cali->txdc_result(&trial, RF_TXDC_PWR_RANGE_ALL)) {
            return -1;
        }

        if (rf_cali_txdc_measure_power(&power[idx])) {
            return -1;
        }

        RF_LOGD("TXDC_POINT axis=%s code=%d hold=%d power=%u",
             sweep_i ? "I" : "Q",
             comp,
             sweep_i ? dc_comp->im : dc_comp->re,
             power[idx]);
        idx++;
    }

    if (rf_cali_txdc_fit(power, &candidate)) {
        return -1;
    }

    RF_LOGD("TXDC_FIT axis=%s candidate=%d",
         sweep_i ? "I" : "Q",
         candidate);

    if (sweep_i) {
        dc_comp->re = candidate;
    }
    else {
        dc_comp->im = candidate;
    }

    return 0;
}

__STATIC int8_t rf_cali_txdc(int8_t pwr_level, uint8_t iter_times)
{
    int8_t ret = -1;
    uint8_t cleanup = 0;
    uint8_t t = 0;
    uint8_t sel_gain = 0;
    uint64_t sel_en = 0;
    complexint16 cur_comp_dc = {0};
    complexint16 legacy_comp_dc = {
        SIGN(NEW_DFE->REG_TPC_CTRL_DCCOMP_I0.bit.CFG_TPC_DCCOMP_I_0, 12),
        SIGN(NEW_DFE->REG_TPC_CTRL_DCCOMP_Q0.bit.CFG_TPC_DCCOMP_Q_0, 12)
    };
    P_RF_CALI_OPS cali = rf_cali.ops;

    if (iter_times == 0)
        iter_times = 1;
    RF_LOGI("TXDC TTG cali pwr %d start===================================================", pwr_level);
    cleanup = 1;
    cali->env_init();
    if (cali->txdc_tx_init(pwr_level))
        goto bail;

    cali->txdcdpd_toggle_mixen(1);
    if (rf_cali_txdc_scan_abb_gain(&sel_gain, &sel_en)) {
        goto bail;
    }

    for (t = 0; t < iter_times; t++) {
        if (rf_cali_txdc_sweep_axis(&cur_comp_dc, 1))
            goto bail;
        if (rf_cali_txdc_sweep_axis(&cur_comp_dc, 0))
            goto bail;
        RF_LOGI("[RF][TXDC][iter %d] @dc_i=%d, @dc_q=%d", t, cur_comp_dc.re, cur_comp_dc.im);
    }

    ret = 0;

bail:
    if (cleanup)
        cali->txdc_tx_deinit();
    if (ret == 0) {
        cali->txdc_result(&cur_comp_dc, RF_TXDC_PWR_RANGE_ALL);
        RF_LOG("[RF][TXDC] @dc_i=%d", cur_comp_dc.re);
        RF_LOG("[RF][TXDC] @dc_q=%d", cur_comp_dc.im);
    } else {
        cali->txdc_result(&legacy_comp_dc, RF_TXDC_PWR_RANGE_ALL);
        RF_LOGW("TXDC TTG cali failed, restore dc_i=%d, dc_q=%d", legacy_comp_dc.re, legacy_comp_dc.im);
    }
    cali->env_deinit();
    RF_LOGI("TXDC_RESULT status=%d i=%d q=%d", ret, cur_comp_dc.re, cur_comp_dc.im);
    RF_LOGI("TXDC TTG cali pwr %d end  ===================================================", pwr_level);
    return ret;
}
#endif

void rf_cali_txdpd_calc_rest_table(complexint16* dpd_para_est_update, complexint16* dpd_para_est_tr, int8_t pwr_step)
{
    P_RF_CALI_OPS cali = rf_cali.ops;
    static const uint16_t gain_off_tbl[][4] = {
        {13014, 10338,  8211,  6523},   /* pwr_step == 2  */
        {10338,  6523,  4115,  2597},   /* pwr_step == 4  */
        {20626, 25967, 32690, 41155},   /* pwr_step == -2 */
        {16384, 16384, 16384, 16384},   /* default        */
    };
    uint8_t sel = (pwr_step == 2) ? 0 : (pwr_step == 4) ? 1 : (pwr_step == -2) ? 2 : 3;
    const uint16_t *gain_off_n2db = gain_off_tbl[sel];
    for (uint8_t para_idx = 0; para_idx < MAX_PARALEN; para_idx++) {
        if(para_idx%5 != 0) {
            dpd_para_est_update[para_idx] = ComplexMultiReal16(dpd_para_est_tr+para_idx,(int16_t)(gain_off_n2db[para_idx%5-1]>>1),13);
        }
        else {
            dpd_para_est_update[para_idx] = dpd_para_est_tr[para_idx];
        }
    }
}

__STATIC int8_t rf_cali_txdpd_process_rest_tables(complexint16* dpd_para_est_update, complexint16* dpd_para_est_tr, P_RF_CALI_DPD_CFG dpd_tr_table)
{
    int8_t dpd_tr_tssi = dpd_tr_table->tssi;
    uint8_t dpd_tr_lut_idx = dpd_tr_table->pred_lut_idx;
    P_RF_CALI_OPS cali = rf_cali.ops;

    for (uint8_t i = 0; i < DPD_REST_TABLE_CNT; i++) {
        int8_t pwr_step = 2 << i;
        int8_t rest_pwr_tssi = dpd_tr_tssi - pwr_step;
        int8_t rest_pred_lut_idx = (int8_t)dpd_tr_lut_idx - i - 1;
        if (rest_pred_lut_idx < 0)
            break;
        rf_cali_txdpd_calc_rest_table(dpd_para_est_update, dpd_para_est_tr, pwr_step);
        cali->txdpd_result((uint8_t)rest_pred_lut_idx, dpd_para_est_update);
        rf_cali_txdpd_print_para((uint8_t)rest_pred_lut_idx, rest_pwr_tssi, dpd_para_est_update);
    }
    return 0;
}

__STATIC int8_t rf_cali_txdpd_process_upper_table(complexint16* dpd_para_est_update, complexint16* dpd_para_est_tr, P_RF_CALI_DPD_CFG dpd_tr_table)
{
    int8_t dpd_tr_tssi = dpd_tr_table->tssi;
    uint8_t dpd_tr_lut_idx = dpd_tr_table->pred_lut_idx;
    P_RF_CALI_OPS cali = rf_cali.ops;

    if (dpd_tr_lut_idx < 5) {
        int8_t pwr_step = -2;
        int8_t upper_pwr_tssi = dpd_tr_tssi - pwr_step;
        uint8_t upper_pred_lut_idx = dpd_tr_lut_idx + 1;
        int8_t dpd_res = 0;

        rf_cali_txdpd_calc_rest_table(dpd_para_est_update, dpd_para_est_tr, pwr_step);
    #if defined(CALI_CHECK_RESULT)
        dpd_res = rf_cali_check_dpd_result(dpd_para_est_update);
        if (dpd_res) {
            RF_LOGW("TXDPD upper table abort since params out of range, use default para!\n");
            for (int i = 0; i < MAX_PARALEN; i++) {
                dpd_para_est_update[i].re = 0;
                dpd_para_est_update[i].im = 0;
            }
            dpd_para_est_update[0].re = 512;
        }
    #endif
        cali->txdpd_result(upper_pred_lut_idx, dpd_para_est_update);
        rf_cali_txdpd_print_para(upper_pred_lut_idx, upper_pwr_tssi, dpd_para_est_update);
    }
    return 0;
}

__STATIC int8_t rf_cali_txdpd(void)
{
    P_RF_CALI_PARAMS params = &rf_cali.params;
    P_RF_CALI_OPS cali = rf_cali.ops;
    uint8_t tbl_idx = params->txdpd_tbl_idx;
    uint8_t iter_times = params->txdpd_iter_times;
    complexint16 mix_off_dc = {0};
    complexint16 dpd_para_est_tr[MAX_PARALEN] = {0};
    complexint16 dpd_para_est_update[MAX_PARALEN] = {0};
    int8_t ret = 0;
#if DPD_LUNA
    __HAL_CRM_LUNA_CLK_ENABLE();
    enable_GINT();
    luna_init();
#endif
    RF_LOGI("TXDPD start==========================================================================\n");
    cali->txdpd_init(0);
    if (tbl_idx < DPD_COMP_TABLE_CNT) {
        if (rf_cali_self_adj_gain(dpd_cfg_table[tbl_idx].tssi)) {
            goto cali_dpd_done;
        }
        #if DPD_LUNA
        rf_cali_txdpd_one_luna(dpd_cfg_table[tbl_idx].pred_lut_idx, dpd_cfg_table[tbl_idx].tssi, iter_times, &mix_off_dc, dpd_cfg_table[tbl_idx].tssi, dpd_cfg_table[tbl_idx].tssi, dpd_para_est_tr);
        #else
        rf_cali_txdpd_one(dpd_cfg_table[tbl_idx].pred_lut_idx, dpd_cfg_table[tbl_idx].tssi, iter_times, &mix_off_dc, dpd_cfg_table[tbl_idx].tssi, dpd_cfg_table[tbl_idx].tssi, dpd_para_est_tr);
        #endif
        rf_cali_txdpd_process_rest_tables(dpd_para_est_update, dpd_para_est_tr, &dpd_cfg_table[tbl_idx]);
        rf_cali_txdpd_process_upper_table(dpd_para_est_update, dpd_para_est_tr, &dpd_cfg_table[tbl_idx]);
    } else {
        for (uint8_t i = 0; i < DPD_COMP_TABLE_CNT; i++)
        {
            if (rf_cali_self_adj_gain(dpd_cfg_table[i].tssi)) {
                ret = -1;
                continue;
            }
        #if DPD_LUNA
            rf_cali_txdpd_one_luna(dpd_cfg_table[i].pred_lut_idx, dpd_cfg_table[i].tssi, iter_times, &mix_off_dc, pwr_idx_dc, pwr_idx_iq, dpd_para_est_tr);
        #else
            rf_cali_txdpd_one(dpd_cfg_table[i].pred_lut_idx, dpd_cfg_table[i].tssi, iter_times, &mix_off_dc, pwr_idx_dc, pwr_idx_iq, dpd_para_est_tr);
        #endif
        #if defined(RF_SELF_CALI_FROM_NV)
            nv_update_selfcali_dpd_params(i, (uint32_t *)dpd_para_est_tr);
        #endif
            if (i == 0)
                rf_cali_txdpd_process_rest_tables(dpd_para_est_update, dpd_para_est_tr, &dpd_cfg_table[0]);
        }
    }
#if 0
    rf_cali_txdc(5, iter_times);
#endif
cali_dpd_done:
    cali->txdpd_deinit();
    cali->txiq_restore_rxiq_result();
    RF_LOGI("TXDPD end============================================================================\n");
    return ret;
}

__STATIC int8_t rf_cali_ppacap_measure_power(P_RF_CALI_OPS cali, int cap_idx, uint8_t ppa_cap, int8_t pwr_idx, complexint16 *iFbSignalVec, uint32_t *power) {
    uint8_t dump_finished = 0, meas_time = 0;
    cali->set_ppa_cap(cap_idx, ppa_cap);
    memset(iFbSignalVec, 0, FB_VEC_SIZE * sizeof(complexint16));
    while (!dump_finished) {
        cali->txdpd_measure(pwr_idx);
        dump_finished = (((uint32_t *)iFbSignalVec)[FB_VEC_SIZE - 1] >> 31) & 0x1;
        if (++meas_time >= POWER_MEASURE_TIMES)
            return -1;
    }
#if defined(PPA_CAP_USE_SOFT_CALC)
    for (int i = 0; i < FB_VEC_SIZE; i++) {
        iFbSignalVec[i].re = SIGN(iFbSignalVec[i].re & 0x0FFF, 12);
        iFbSignalVec[i].im = SIGN(iFbSignalVec[i].im & 0x0FFF, 12);
    }
    CalculatePowerEst(iFbSignalVec, power);
#else
    *power = wf_cali_read_hw_power_without_dc();
#endif
    return 0;
}

__STATIC int8_t rf_cali_ppacap(void)
{
    uint32_t power = 0, tmp_pwr = 0, target_pwr = 0, rec_target_pwr = 0, min_delta_pwr = 0xffffffff;
    uint8_t ppa_cap = 0, max_pos = 0, tar_pos = 0, tar_pos_mid = 0, tar_pos_low = 0, tar_pos_high = 0;
    P_RF_CALI_OPS cali = rf_cali.ops;
    complexint16 *iFbSignalVec = (complexint16 *)CALI_MEM_START_ADDR;
    uint8_t rec_cap_0 = cali->get_ppa_cap(0);
    uint8_t rec_cap_1 = cali->get_ppa_cap(1);
    uint8_t rec_cap_2 = cali->get_ppa_cap(2);
    int8_t tx_power = 12;

    cali->txdpd_init(0);
    cali->txdcdpd_toggle_mixen(1);
    rf_cali.owner->ops->set_channel(2442);
    rf_udelay(100);

    /* 1. 找最大功率点 */
    for (ppa_cap = 0; ppa_cap < 32; ppa_cap++) {
        if (rf_cali_ppacap_measure_power(cali, 1, ppa_cap, tx_power, iFbSignalVec, &power)) {
            RF_LOGW("2442M measure ppa cap timeout\n");
            goto fail;
        }
        if (ppa_cap && power < tmp_pwr) {
            max_pos = ppa_cap - 1;
            break;
        }
        tmp_pwr = power;
    }
    if (max_pos > 11) {
        RF_LOGE("Chip violation on PPA cap calibration, max power position > 11\n");
        goto fail;
    }

    /* 2. 2442M目标功率 */
    tar_pos_mid = max_pos + 12;
    if (rf_cali_ppacap_measure_power(cali, 1, tar_pos_mid, tx_power, iFbSignalVec, &target_pwr)) {
        RF_LOGE("2412M measure ppa cap timeout\n");
        goto fail;
    }
    RF_LOGI("[RF][PPA_CAP][chan2442] target_pwr=%u max_pos=%d @tar_pos=%d ", target_pwr, max_pos, tar_pos_mid);

    /* 3. 2417M寻找最接近目标功率点 */
    rf_cali.owner->ops->set_channel(2417);
    rf_udelay(100);
    min_delta_pwr = 0xffffffff;
    for (ppa_cap = tar_pos_mid; ppa_cap < 32; ppa_cap++) {
        if (rf_cali_ppacap_measure_power(cali, 0, ppa_cap, tx_power, iFbSignalVec, &power)) {
            RF_LOGE("2417M measure ppa cap timeout\n");
            goto fail;
        }
        tmp_pwr = abs((int32_t)power - (int32_t)target_pwr);
        if (tmp_pwr < min_delta_pwr) {
            min_delta_pwr = tmp_pwr;
            tar_pos = ppa_cap;
            rec_target_pwr = power;
        } else {
            break;
        }
    }
    tar_pos_low = tar_pos;
    if (tar_pos_low > PPA_CAP_UP_THD) {
        RF_LOGW("Abort since ppa_cap_0(%d) > UP_THRESHOLD(%d)", tar_pos_low, PPA_CAP_UP_THD);
        goto fail;
    }
    cali->set_ppa_cap(0, tar_pos_low);
    RF_LOGI("[RF][PPA_CAP][chan2417] low_target_pwr=%u @tar_pos=%d", rec_target_pwr, tar_pos_low);

    /* 4. 2462M寻找最接近目标功率点 */
    rf_cali.owner->ops->set_channel(2462);
    rf_udelay(100);
    min_delta_pwr = 0xffffffff;
    for (ppa_cap = tar_pos_mid; ppa_cap > 0; ppa_cap--) {
        if (rf_cali_ppacap_measure_power(cali, 2, ppa_cap, tx_power, iFbSignalVec, &power)) {
            RF_LOGI("2462M measure ppa cap timeout\n");
            goto fail;
        }
        tmp_pwr = abs((int32_t)power - (int32_t)target_pwr);
        if (tmp_pwr < min_delta_pwr) {
            min_delta_pwr = tmp_pwr;
            tar_pos = ppa_cap;
            rec_target_pwr = power;
        } else {
            break;
        }
    }
    tar_pos_high = tar_pos;
    if (tar_pos_high < PPA_CAP_DOWN_THD) {
        RF_LOGW("Abort since ppa_cap_2(%d) < DOWN_THRESHOLD(%d)", tar_pos_high, PPA_CAP_DOWN_THD);
        goto fail;
    }
    cali->set_ppa_cap(2, tar_pos_high);
    RF_LOGI("[RF][PPA_CAP][chan2462] high_target_pwr=%u @tar_pos=%d", rec_target_pwr, tar_pos_high);
    #if defined(RF_SELF_CALI_FROM_NV)
        nv_update_selfcali_ppa_cap_params(&tar_pos_low, &tar_pos_mid, &tar_pos_high);
    #endif
    cali->txdpd_deinit();
    return 0;

fail:
    cali->set_ppa_cap(0, rec_cap_0);
    cali->set_ppa_cap(1, rec_cap_1);
    cali->set_ppa_cap(2, rec_cap_2);
    RF_LOGI("[RF][PPA_CAP] Abort and restore: cap0=%d, cap1=%d, cap2=%d\n", rec_cap_0, rec_cap_1, rec_cap_2);
    #if defined(RF_SELF_CALI_FROM_NV)
        nv_update_selfcali_ppa_cap_params(&rec_cap_0, &rec_cap_1, &rec_cap_2);
    #endif
    cali->txdpd_deinit();
    return -1;
}

__STATIC int32_t rf_cali_bootup_proc_wf(void)
{
    P_RF_CALI_PARAMS params = &rf_cali.params;
    uint8_t i = 0;

    rf_cali.ops->env_init();
    if(!params->rxrc_disable)
    {
        rf_cali_rxrc();
    }

    if(!params->rxdcoc_disable)
    {
        while(rf_cali_rxdcoc(2442, 8, 1))
        {
            i++;
            if (i > 2) {
                /* If 3 times of calibration are all failed on 2442, then do it on 2399. */
                rf_cali_rxdcoc(2399, 8, 1);
                break;
            }
        }
    }

    if(!params->rxiq_disable)
    {
        rf_cali_rxiq_wf();
    }

    rf_cali.ops->env_deinit();

    return 0;
}

#if defined(RFCALI_BT_EN)
void rf_cali_rxdcoc_bt()
{
    uint16_t freq[3] = {2414, 2440, 2467};
    uint8_t lna_gain[3] = {2, 6, 8};
    RF_CALI_RXDCOC_WORD word_ref[2];
    RF_CALI_RXDCOC_WORD word_dft;
    RF_CALI_RXDCOC_WORD word_tmp[2];

    // first trriger bt rxdcoc calibrate, auto set dcoc_sc
    rf_cali_rxdcoc(2399, 8, 1);
    bt_get_dcoc_word(&word_ref[0]);
    rf_cali_rxdcoc(2483, 8, 0);
    bt_get_dcoc_word(&word_ref[1]);
    RF_LOGD("BT RXDCOC 2399 ref, dci:%d,dcq:%d,sc_i:%d,sc_q:%d\n", word_ref[0].dac_i, word_ref[0].dac_q, word_ref[0].dac_sc_i, word_ref[0].dac_sc_q);
    RF_LOGD("BT RXDCOC 2483 ref, dci:%d,dcq:%d,sc_i:%d,sc_q:%d\n", word_ref[1].dac_i, word_ref[1].dac_q, word_ref[1].dac_sc_i, word_ref[1].dac_sc_q);

    if ((word_ref[0].dac_i & 0x80) == (word_ref[1].dac_i & 0x80))
    {
        word_dft.dac_i = ((uint16_t)word_ref[0].dac_i + (uint16_t)word_ref[1].dac_i)/2;
    }
    else
    {
        word_dft.dac_i = word_ref[0].dac_i;
    }
    if ((word_ref[0].dac_q & 0x80) == (word_ref[1].dac_q & 0x80))
    {
        word_dft.dac_q = ((uint16_t)word_ref[0].dac_q + (uint16_t)word_ref[1].dac_q)/2;
    }
    else
    {
        word_dft.dac_q = word_ref[0].dac_q;
    }
    word_dft.dac_sc_i = word_ref[0].dac_sc_i;
    word_dft.dac_sc_q = word_ref[0].dac_sc_q;
    RF_LOGI("BT RXDCOC default, dci:%d,dcq:%d,sc_i:%d,sc_q:%d\n", word_dft.dac_i, word_dft.dac_q, word_dft.dac_sc_i, word_dft.dac_sc_q);

    for (uint8_t i=0; i<3; i++)
    {
        for (uint8_t j=0; j<3; j++)
        {
            rf_cali_rxdcoc(freq[i], lna_gain[j], 0);
            bt_get_dcoc_word(&word_tmp[0]);
            rf_cali_rxdcoc(freq[i], lna_gain[j], 0);
            bt_get_dcoc_word(&word_tmp[1]);

            if ((abs(rmv_dirc(word_dft.dac_i) - rmv_dirc(word_tmp[1].dac_i)) > (dcoc_diff_thred+5))
                || (abs(rmv_dirc(word_dft.dac_q) - rmv_dirc(word_tmp[1].dac_q)) > (dcoc_diff_thred+5))
                || (abs(rmv_dirc(word_tmp[0].dac_i) - rmv_dirc(word_tmp[1].dac_i)) > dcoc_diff_thred)
                || (abs(rmv_dirc(word_tmp[0].dac_q) - rmv_dirc(word_tmp[1].dac_q)) > dcoc_diff_thred))
            {
                g_bt_rxdc_comp[i][j].dac_i = word_dft.dac_i;
                g_bt_rxdc_comp[i][j].dac_q = word_dft.dac_q;
                g_bt_rxdc_comp[i][j].dac_sc_i = word_dft.dac_sc_i;
                g_bt_rxdc_comp[i][j].dac_sc_q = word_dft.dac_sc_q;
                RF_LOGW("BT RXDCOC diff greater then diff_thred, i:%d,j:%d,dci_diff:%d,dcq_diff:%d,dft_dci_diff:%d,dft_dcq_diff:%d\n", i, j,\
                        (abs(rmv_dirc(word_tmp[0].dac_i) - rmv_dirc(word_tmp[1].dac_i))),\
                        (abs(rmv_dirc(word_tmp[0].dac_q) - rmv_dirc(word_tmp[1].dac_q))),\
                        (abs(rmv_dirc(word_dft.dac_i) - rmv_dirc(word_tmp[1].dac_i))),\
                        (abs(rmv_dirc(word_dft.dac_q) - rmv_dirc(word_tmp[1].dac_q))));

                RF_LOGW("BT RXDCOC use default, i:%d,j:%d,dci:%d,dcq:%d,sc_i:%d,sc_q:%d\n", i, j, g_bt_rxdc_comp[i][j].dac_i, g_bt_rxdc_comp[i][j].dac_q, g_bt_rxdc_comp[i][j].dac_sc_i, g_bt_rxdc_comp[i][j].dac_sc_q);
            }
            else
            {
                bt_get_dcoc_word(&g_bt_rxdc_comp[i][j]);
            }

        }
    }

    for (uint8_t i=0; i<3; i++)
    {
        for (uint8_t j=0; j<3; j++)
        {
            RF_LOGI("BT RXDCOC %d,dci:%d,dcq:%d,sc_i:%d,sc_q:%d\n", 3*i+j, g_bt_rxdc_comp[i][j].dac_i, g_bt_rxdc_comp[i][j].dac_q, g_bt_rxdc_comp[i][j].dac_sc_i, g_bt_rxdc_comp[i][j].dac_sc_q);
        }
    }

    bt_set_dcoc_word(g_bt_rxdc_comp, 3, 3);

}

__STATIC int32_t rf_cali_bootup_proc_bt(void)
{
    P_RF_CALI_PARAMS params = &rf_cali.params;
    uint8_t i = 0;

    rf_cali.ops->env_init();

    //rf_cali_rxrc();
    if(!params->rxdcoc_disable)
    {
        rf_cali_rxdcoc_bt();
    }

    if(!params->rxiq_disable)
    {
        rf_cali_rxiq_bt();
    }

    rf_cali.ops->env_deinit();
    return 0;
}
#endif

__STATIC int8_t rf_cali_ppacap_proc(void)
{
    RF_LOGI("rf_cali_ppacap_proc\n");
    rf_cali.ops->env_init();
    rf_cali_ppacap();
    rf_cali.ops->env_deinit();
    return 0;
}

__STATIC int8_t rf_ppacap_update_nv(void)
{
    P_RF_CALI_OPS cali = rf_cali.ops;
    uint8_t rec_cap_0 = cali->get_ppa_cap(0);
    uint8_t rec_cap_1 = cali->get_ppa_cap(1);
    uint8_t rec_cap_2 = cali->get_ppa_cap(2);

    #if defined(RF_SELF_CALI_FROM_NV)
    nv_update_selfcali_ppa_cap_params(&rec_cap_0, &rec_cap_1, &rec_cap_2);
    #endif
    return 0;
}

__STATIC int32_t rf_cali_runtime_proc(uint32_t log_level)
{
    uint32_t saved_cloglvl = rfloglvl;
#define RUNTIME_TS_DEBUG 0
#if RUNTIME_TS_DEBUG
    uint32_t t_s = MEM_RD32(0x4B700120);
    uint32_t t_e = 0;
#endif
    P_RF_CALI_PARAMS params = &rf_cali.params;
    int32_t cali_ret = 0;

    #ifdef MFG_RAM_TEST
    return 0;
    #endif
    if (log_level != -1)
        rfloglvl = log_level;
    if (IP_WIFI_MAC_CORE->REG_STATECNTRLREG.bit.CURRENTSTATE) //Check MAC_STATE is IDLE
    {
        RF_LOGE("rf_cali_runtime_proc MAC_STATE is not IDLE, skip calibration!\n");
        return -1;
    }
    if (cali_runtime_state == CALI_RUNTIME_STATE_ONGOING)
        return -1;
    cali_runtime_state = CALI_RUNTIME_STATE_ONGOING;

    rf_cali.ops->env_init();
    if (!params->txdpd_disable) {
        rf_cali_txiq_fb(11);
        rf_cali.ops->env_deinit();
        rf_cali.ops->env_init();
        cali_ret = rf_cali_txdpd();
    }
    rf_cali.ops->env_deinit();
    cali_runtime_state = CALI_RUNTIME_STATE_IDLE;
    ls_dpd_mark_nv(false);  /* 清 dpd_from_nv(实时校准已覆盖NV预设) */
#if CALI_BUF==0
    memset((void *)CALI_MEM_START_ADDR, 0, (CALI_MEM_END_ADDR - CALI_MEM_START_ADDR));
#endif
    /* runtime cali (connect / temp_sense) must not touch OTP/NV/body: the
     * just-calibrated results are already applied to hardware by the cali ops
     * above. Persisting to NV is the CLI path's job (rf_selfcali_one_time_proc). */
#if RUNTIME_TS_DEBUG
    t_e = MEM_RD32(0x4B700120);
    RF_LOGW("rf_cali_runtime_proc time cost=%d\n", t_e - t_s);
#endif
    if (log_level != -1)
        rfloglvl = saved_cloglvl;
    return cali_ret;
}

int32_t ls_rf_cali_probe(rf_cali_runtime *do_rfcali, void *params)
{
    uint8_t mode;
    if (params && (&rf_cali.params != params))
        memcpy(&rf_cali.params, params, sizeof(rf_cali.params));
    mode = rf_cali.params.mode;
    RF_LOGI("==== rf_cali_probe mode_%s start ==========\n", mode?"bt":"wf");

    if ((mode != RFCALI_MODE_WF) && (mode != RFCALI_MODE_BT))
    {
        RF_LOGE("rf_cali_probe don't support mode(%d)!\n", mode);
        goto bail;
    }

#if defined(RFCALI_BT_EN)
    if (mode == RFCALI_MODE_BT)
    {
        rf_cali.ops = &bt_cali_ops;
        rf_cali_bootup_proc_bt();
    }
#endif

#if defined(RFCALI_WF_EN)
    if (mode == RFCALI_MODE_WF)
    {
        rf_cali.ops = &wf_cali_ops;
        rf_cali_bootup_proc_wf();
    }
#endif

    if (rf_cali.ops == NULL)
    {
        RF_LOGE("rf_cali_probe macro restrict to support mode(%s)!\n", mode?"bt":"wf");
        goto bail;
    }

#if defined(RFCALI_WF_EN)
    rf_cali.ops = &wf_cali_ops;
    rf_cali.redo_cali = rf_cali_runtime_proc;// wifi tx dpd cali

    if (do_rfcali)
    {
        *do_rfcali = rf_cali_runtime_proc;
    }
#endif

    RF_LOGI("==== rf_cali_probe mode_%s done! ==========\n", mode?"bt":"wf");
    return 0;
bail:
    return -1;
}

static void set_rf_params(P_RF_CALI_PARAMS p, uint8_t mode)
{
    p->mode = mode;
    p->rxdcoc_disable = 0;
    p->rxrc_disable = (mode == RFCALI_MODE_BT);
    p->rxiq_disable = 0;
    p->txiq_disable = (mode == RFCALI_MODE_BT);
    p->txdpd_disable = (mode == RFCALI_MODE_BT);

    if (mode == RFCALI_MODE_WF) {
        p->txiq_iter_times = 10;
        p->txdpd_tbl_idx = 2; // Calibrate 16dBm point, other points are calculated by software
        p->txdpd_iter_times = 5;
        p->txdpd_fb_gain = 0xff;
    }
}

int8_t rf_selfcali_one_time_proc(int8_t ppa_cali)
{
    int8_t ret = 0;

#if defined(RFCALI_WF_EN)
    uint16_t chan[3] = {2412, 2462, 2442};

    RF_LOGI("[ATTENTION]!! start to do selfcali process !! cali addr %x end addr %x\n", CALI_MEM_START_ADDR, CALI_MEM_END_ADDR);
    rf_cali.ops = &wf_cali_ops;
#if defined(RF_SELF_CALI_FROM_NV)
    nv_selfcali_init();
#endif
    rf_cali_bootup_proc_wf();
    if (ppa_cali) {
        rf_cali_ppacap_proc();
    }
    else {
        rf_ppacap_update_nv();
    }
#if defined(RF_SELF_CALI_FROM_NV)
    /* txdpd_tbl_idx arrives as 2 (power-on set_rf_params) and the
     * single-table branch never stages DPD tables into nv_selfcali_cfg.
     * Burning needs all DPD_COMP_TABLE_CNT tables staged fresh per channel,
     * so force the multi-table branch for this run only. */
    uint8_t txdpd_tbl_idx_saved = rf_cali.params.txdpd_tbl_idx;
    rf_cali.params.txdpd_tbl_idx = 0xff;
#endif
    for (int i = 0; i < 3; i++) {
        ls_rf_set_channel(chan[i]);
        rf_udelay(100);
        int8_t ch_ret = rf_cali_runtime_proc(-1);
        if (ch_ret) {
            RF_LOGW("selfcali chan[%d] freq=%d failed, ret=%d\n", i, chan[i], ch_ret);
            ret = -1;
        } else {
            RF_LOGI("selfcali chan[%d] freq=%d ok\n", i, chan[i]);
        }
    }
#if defined(RF_SELF_CALI_FROM_NV)
    /* Restore for connect-time DPD tracking (1+2 table mode). */
    rf_cali.params.txdpd_tbl_idx = txdpd_tbl_idx_saved;
#endif
#if defined(RF_SELF_CALI_FROM_NV)
    /* Burn to OTP/NV on this CLI-triggered path. Runtime cali never burns
     * (burn/load were removed from rf_cali_runtime_proc). Skip the burn on
     * cali failure: nv_selfcali_cfg then holds a partial/stale image and
     * erasing the NV slot would destroy the last-known-good config. */
    if (ret) {
        RF_LOGE("selfcali failed, skip NV burn to keep last-known-good\n");
    } else {
        ret = nv_selfcali_burn_config();
        if (ret)
            RF_LOGW("nv_selfcali_burn_config failed, ret=%d (-1=flag not set/mismatch, -2=sanity fail, -3=flash io)\n", ret);
        else
            RF_LOGI("nv_selfcali_burn_config ok, image persisted to NV\n");
    }
#endif
    RF_LOGI("[ATTENTION]!! selfcali process done, ret=%d !!\n", ret);
#endif
    return ret;
}

extern int8_t  wf_power_offset_reg[3];
int ls_rf_cali_redo(int8_t ppa_cap)
{
    int res = 0;

    if (ppa_cap)
        memset(wf_power_offset_reg, 0, sizeof(wf_power_offset_reg));

    res = wifi_free_rx_buff();
    if (res) {
        RF_LOGI("free rx buff fail \n");
        return res;
    }
#if defined(RF_SELF_CALI_FROM_NV)
    /* CLI path: run the full self-cali (burns to OTP/NV inside
     * rf_selfcali_one_time_proc when calibration succeeded) + reload from
     * the persisted image so RAM and flash stay in sync. */
    res = rf_selfcali_one_time_proc(ppa_cap);
    RF_LOGI("redo_cali: one_time_proc ret=%d\n", res);
    if (nv_selfcali_load_config()) {
        RF_LOGW("redo_cali: load selfcali config from NV failed\n");
        if (!res)
            res = -1;
    } else {
        RF_LOGI("redo_cali: load selfcali config from NV ok\n");
    }
#else
    rf_cali_runtime_proc(-1);
#endif
    wifi_reinit_rx_buff();
    RF_LOGI("redo_cali: done, res=%d\n", res);
    return res;
}

int32_t ls_rf_cali_proc(void)
{
    int32_t status = 0;
#if defined(RF_SELF_CALI_FROM_NV)
    int8_t res = 0;
#endif
#if RFCALI_WF_EN == 1 || RFCALI_BT_EN == 1
    P_RF_CALI_PARAMS p = &rf_cali.params;
#endif
    ls_rf_probe();

#if defined(RF_SELF_CALI_FROM_NV)
    nv_selfcali_init();
#endif

#if RFCALI_WF_EN == 1
    set_rf_params(p, RFCALI_MODE_WF);
    ls_rf_cali_probe(NULL, p);
#endif

#if (RFCALI_WF_EN == 1) || (RFCALI_BT_EN == 1)
    wf_macbyp_clken_set(1);
    wf_crm_rcclkforce_setf(1);
    newriu_init();
    #if defined(MFG_RF_TEST) || BOOT_BT_TXIQ_CALI_EN
    if (!p->txiq_disable) {
        rf_cali_bootup_txiq();
    }
    #endif
    #if BOOT_BT_TXDC_CALI_EN
    if (!p->txiq_disable) {
        rf_cali_bootup_txdc();
    }
    #endif
#if 0
#if !defined(RF_SELF_CALI_FROM_NV)
#else
#if RF_BOARD_VER == 2
    goto selfcali_bail;
#endif
    if (!nv_selfcali_head_check()) {
        goto selfcali_bail;
    }
    res = rf_selfcali_one_time_proc(1);
selfcali_bail:
#endif
#endif
#endif

#if RFCALI_BT_EN == 1
    set_rf_params(p, RFCALI_MODE_BT);
    ls_rf_cali_probe(NULL, p);
#endif
#if RFCALI_WF_EN == 1
    set_rf_params(p, RFCALI_MODE_WF);
#endif

#if defined(RF_SELF_CALI_FROM_NV)
    /* Power-on path: only the persisted image is authoritative. The RAM
     * nv_selfcali_cfg is (re)filled by this load; nothing else seeds it. */
    nv_selfcali_load_config();
#endif
    return status;
}
