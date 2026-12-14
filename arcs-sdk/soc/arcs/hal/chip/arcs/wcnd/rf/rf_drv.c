/**
 ****************************************************************************************
 *
 * @file rf_drv.c
 *
 * @brief functions of RF driver
 *
 * Copyright (C) ListenAI 2020-2023
 *
 * Created on: Nov 30, 2023
 *
 *      Author: leifeng
 *
 ****************************************************************************************
 */


#include "systick.h"
#include "arcs_ap.h"
#include "rf_drv.h"
#include "rf_cali.h"
#include "ClockManager.h"
#include "nv_config.h"
#include "ls_misc.h"
#include "wf_soc_drv.h"
#include "rf_log.h"

#include <string.h>

#include "nv_otp.h"
#include "rf_fxp.h"

#define RFIF IP_RFIF
#define AON_CTRL IP_AON_CTRL
#define CMN_SYS IP_SYSCTRL
#define CMN_IOMUX IP_CMN_IOMUX
#define GPIOA IP_GPIOA
#define FLASH_NV_BASE_ADDR 0x301FF800

#define RF_PPA_GAIN_WF_BASE_ADDR    ((uint32_t)&RFIF->REG_TX_LOGIC4.all)
#define RF_PPA_GAIN_BT_BASE_ADDR    ((uint32_t)&RFIF->REG_TX_LOGIC1.all)
#define RF_DIG_GAIN_WF_BASE_ADDR    ((uint32_t)&IP_NEW_DFE->REG_CFR_POST_DIG_GAIN_0.all)
#define MEM_RD32(addr)              (*(volatile uint32_t *)(addr))
#define MEM_WR32(addr, value)       (*(volatile uint32_t *)(addr)) = (value)
#define READ8_F(addr_oft) (*(volatile uint8_t *)(FLASH_NV_BASE_ADDR+addr_oft))
#define ARRAY_SIZE(arr)              (sizeof(arr) / sizeof((arr)[0]))

#if RF_BOARD_VER == 2
#define TEMP_BOTTOM (-35)
#else
#define TEMP_BOTTOM (-25)
#endif

#define TEMP_STEP (10)
#define TEMP_REG_NUM 2
#define TEMP_LDO_THRESH (-20)

extern uint8_t wf_power_offset_en;

static void rf_set_wf_ppa_gain(uint8_t index, uint8_t ppa_val);

uint32_t rfloglvl = CLOG_LEVEL_WARN;//CLOG_LEVEL_DEBUG;

#if CONFIG_PM
struct rf_reg_info
{
    volatile uint32_t *addr;
    uint32_t len;
    uint32_t *value;
};

#define RF_REG_RANGE(reg, n)    {&(reg).all, (n), (uint32_t [n]){0}}

static const struct rf_reg_info rf_reg_context[] =
{
    /* ---- RFIF ---- */
#if defined(WCN_TYPE_BT)
    RF_REG_RANGE(IP_RFIF->REG_CTRL0, 1),                        /* BT force/coexistence; WiFi fields are reinitialized by PHY */
#endif
    RF_REG_RANGE(IP_RFIF->REG_DELAY_CTRL0, 3),                  /* rf_delay_config */
    RF_REG_RANGE(IP_RFIF->REG_TX_DAC_LOGIC0, 1),                /* RFDAC trim: POR and temperature compensation */
    RF_REG_RANGE(IP_RFIF->REG_SX_REG0, 3),                      /* SX_REG0 (LDO trim) through SX_REG1 */
    RF_REG_RANGE(IP_RFIF->REG_SX_REG3, 1),                      /* SX_REG3 (VCO KVCO and VARBIAS RC_SEL) */
    RF_REG_RANGE(IP_RFIF->REG_LOGEN_LOGIC0, 1),                 /* rf_war_config */
#if defined(WCN_TYPE_BT)
    RF_REG_RANGE(IP_RFIF->REG_RX_LOGIC5, 50),                   /* LNA bias, BT/WiFi DCOC, LNA ATT and ABB_CAP */
#else
    /* Skip BT DCOC DAC tables (RX_LOGIC7-15/29-37) without BT. */
    RF_REG_RANGE(IP_RFIF->REG_RX_LOGIC5, 2),
    RF_REG_RANGE(IP_RFIF->REG_RX_LOGIC16, 13),
    RF_REG_RANGE(IP_RFIF->REG_RX_LOGIC38, 17),
#endif
    RF_REG_RANGE(IP_RFIF->REG_RX_LOGIC58, 6),                   /* LNA HG bias and RX_REG3 */
    RF_REG_RANGE(IP_RFIF->REG_RX_LOGIC62, 1),                   /* DCOC SCQ */
    RF_REG_RANGE(IP_RFIF->REG_TX_LOGIC0, 19),                   /* PPA gain/cap, PA bias/cap and ABB TIA RFB */

    /* ---- NEW_DFE ---- */
    /* PHY resume does not repeat channel-specific spur elimination. Restore
     * the DFE settings here; WIFI_CTRL spur settings are outside RF scope. */
    RF_REG_RANGE(IP_NEW_DFE->REG_NEW_DFE_NOTCH_COEF, 3),
    RF_REG_RANGE(IP_NEW_DFE->REG_AGC_TOP_CFG0, 2),
    RF_REG_RANGE(IP_NEW_DFE->REG_AGC_STAG_CFG0, 4),
    RF_REG_RANGE(IP_NEW_DFE->REG_AGC_STAG_CFG6, 1),
    RF_REG_RANGE(IP_NEW_DFE->REG_DFE_SPUR_CANCEL_CTRL0, 2),
    RF_REG_RANGE(IP_NEW_DFE->REG_TX_CFR_COMMON_13, 3),
    RF_REG_RANGE(IP_NEW_DFE->REG_DAC_PRE_AND_POST_DC_COMP, 1),
    /* Six DPD tables of 15 words. Skip reserved word 0x3DC, as in
     * wf_cali_txdpd_result(). Runtime calibration only stores these in HW. */
    RF_REG_RANGE(IP_NEW_DFE->REG_PRE_D_PARA_A00_0, 40),           /* 0x33C-0x3D8 */
    RF_REG_RANGE(IP_NEW_DFE->REG_PRE_D_PARA_A20_2, 50),           /* 0x3E0-0x4A4 */
    RF_REG_RANGE(IP_NEW_DFE->REG_RXIQ_BANK0_CFG0, 6),            /* RXIQ banks 0/1 */
    RF_REG_RANGE(IP_NEW_DFE->REG_CFR_POST_DIG_GAIN_0, 10),       /* Digital gain indices 0-18 */
    RF_REG_RANGE(IP_NEW_DFE->REG_PRE_D_EN_AND_LUT_IDX_0, 5),     /* DPD mapping retained with dpd_cfg_table */
    RF_REG_RANGE(IP_NEW_DFE->REG_RX_FDIQ_COMP_6, 1),
    RF_REG_RANGE(IP_NEW_DFE->REG_TPC_CTRL_COMMON, 1),            /* Power limits and temperature offset */
    RF_REG_RANGE(IP_NEW_DFE->REG_TPC_CTRL_IQCOMP_I0, 40),        /* TXIQ I/Q and TXDC I/Q */

    /* ---- CMN / IOMUX (rf_por_config) ---- */
    RF_REG_RANGE(IP_CMN_SYS->REG_SYS_EFUSE_SEL, 1),
    RF_REG_RANGE(IP_CMN_IOMUX->REG_PAD_FLASHIO_00, 6),
};

/* Set after saving registers, clear after restoring them. During PHY resume,
 * skip DPD remapping with the not-yet-restored power offset and NV table reloads;
 * restore the saved coefficients/mapping without changing dpd_cfg_table. */
static volatile uint8_t rf_pm_suspended;

static void rf_save_regs(void)
{
    for (int32_t i = 0; i < ARRAY_SIZE(rf_reg_context); i++)
    {
        for (int32_t j = 0; j < rf_reg_context[i].len; j++)
        {
            rf_reg_context[i].value[j] = MEM_RD32(&rf_reg_context[i].addr[j]);
        }
    }
}

static void rf_restore_regs(void)
{
    for (int32_t i = 0; i < ARRAY_SIZE(rf_reg_context); i++)
    {
        for (int32_t j = 0; j < rf_reg_context[i].len; j++)
        {
            MEM_WR32(&rf_reg_context[i].addr[j], rf_reg_context[i].value[j]);
        }
    }
}
#endif

static uint8_t g_wf_ppa_gain_table[19] = {
    #include "rf_ppa_gain_cfg.h"
};

extern uint32_t  CALI_MEM_START_ADDR;
extern uint32_t  CALI_MEM_MID_ADDR;
extern uint32_t  CALI_MEM_END_ADDR;
extern uint32_t CALI_MEM_START_OFFSET;
extern uint32_t CALI_MEM_MID_OFFSET;
extern uint32_t CALI_MEM_END_OFFSET;

_PM_TEXT_TEXT int rf_udelay(uint32_t us)
{
#if 1
    volatile int ret = 0;
    for(int i = 0; i < us; i++)
    {
        for(int j = 0; j < 100; j++)
            ret += j;
    }
    return ret;
#else
    SysTick_Delay_Us(us);
#endif
}

static void wf_clk_init(void)
{
    RFIF->REG_CTRL0.bit.WF_START = 1;
    IP_SYSNODEF->REG_BBPLL_CFG0.bit.BBPLL_ADDABUF_WFCLKEN = 0x1;
#if 0
    RFIF->REG_ADDA_CLKGEN_LOGIC0.bit.REG_RXADC_CLK_SEL_DIG = 0x4;  // fetx_clk=40HMz
    RFIF->REG_ADDA_CLKGEN_LOGIC0.bit.REG_RFDAC_CLK_SEL_DIG = 0x1;  // fedac_clk=160/1=160MHz
    RFIF->REG_ADDA_CLKGEN_LOGIC0.bit.REG_RSSIADC_CLK_SEL_DIG = 0x2;  // rssiadc_clk_out=160/2=80MHz
    //RFIF->REG_ADDA_CLKGEN_LOGIC.bit.CLK_COHERENCE_FORCE  = 0x1;
    //RFIF->REG_ADDA_CLKGEN_LOGIC.bit.REG_CLK_COHERENCE    = 0x1;
#endif
}

void bt_clk_init(void)
{
    //RFIF->REG_CTRL0.bit.WF_START = 1;
    if(IP_SYSNODEF->REG_BBPLL_CFG0.bit.BBPLL_ENABLE ==0)  //set at bootclk_init
    {
        BBPLL_Init();
    }
    while(!IP_SYSNODEF->REG_BBPLL_CFG0.bit.BBPLL_LOCK);

    IP_SYSNODEF->REG_BBPLL_CFG0.bit.BBPLL_ADDABUF_BTCLKEN = 0x1;

    IP_SYSCTRL->REG_PERI_CLK_CFG6.bit.ENA_BT_HCLK = 0x1;

    IP_SYSCTRL->REG_PERI_CLK_CFG6.bit.ENA_RFIF_CLK = 0x1;

}

uint8_t rf_get_version(void)
{
    return RF_OPS_API_VER_CURRENT;
}

void rf_por_config(void)
{
    IP_RFIF->REG_SX_REG3.bit.RF_SX_VCO_KVCO = 7; /* Product RF tuning; retain across release updates. */
    IP_RFIF->REG_SX_REG3.bit.RF_SX_VCO_VARBIAS_RC_SEL = 0;
    /* Following code piece is generated from Arcs_D0_POR.xls (RF, register/rfif_reg.h) */
    IP_RFIF->REG_TX_LOGIC9.bit.REG_RF_TX_PA_BIASL_WF_OFDM = 9; // fkxiong@2024-11-18
    IP_RFIF->REG_TX_LOGIC9.bit.REG_RF_TX_PA_BIASL_WF_DSSS = 10; // fkxiong@2024-11-14
    IP_RFIF->REG_TX_LOGIC0.bit.REG_RF_TX_PPA_CAP_SW_WF_0_DSSS = 15; // fkxiong@2025-01-20
    IP_RFIF->REG_TX_LOGIC0.bit.REG_RF_TX_PPA_CAP_SW_WF_1_DSSS = 12; // fkxiong@2025-01-20
    IP_RFIF->REG_TX_LOGIC1.bit.REG_RF_TX_PPA_CAP_SW_WF_2_DSSS = 10; // fkxiong@2025-01-20
    IP_RFIF->REG_RX_LOGIC5.bit.REG_RF_RX_LNA_LG_IB_BT_1 = 8; // ltnie@2024-11-14
    IP_RFIF->REG_RX_LOGIC5.bit.REG_RF_RX_LNA_LG_IB_BT_2 = 7; // ltnie@2024-11-14
    IP_RFIF->REG_RX_LOGIC5.bit.REG_RF_RX_LNA_LG_IB_BT_3 = 6; // ltnie@2024-11-14
    IP_RFIF->REG_RX_LOGIC5.bit.REG_RF_RX_LNA_LG_IB_WF_0 = 13; // ltnie@2024-11-14
    IP_RFIF->REG_RX_LOGIC5.bit.REG_RF_RX_LNA_LG_IB_WF_1 = 15; // ltnie@2024-11-14
    IP_RFIF->REG_RX_LOGIC6.bit.REG_RF_RX_LNA_LG_IB_WF_2 = 13; // ltnie@2024-11-14
    IP_RFIF->REG_RX_LOGIC6.bit.REG_RF_RX_LNA_LG_IB_WF_3 = 11; // ltnie@2024-11-14
    IP_RFIF->REG_RX_LOGIC6.bit.REG_RF_RX_LNA_LG_IB_WF_4 = 9; // ltnie@2024-11-14
    IP_RFIF->REG_RX_LOGIC52.bit.REG_RF_RX_LNA_LG_ATT_RIN_WF_0 = 7; // ltnie@2024-11-14
    IP_RFIF->REG_RX_LOGIC58.bit.REG_RF_RX_LNA_HG_IB_BT_5 = 4; // ltnie@2024-11-14
    IP_RFIF->REG_RX_LOGIC58.bit.REG_RF_RX_LNA_HG_IB_BT_6 = 4; // ltnie@2024-11-14
    IP_RFIF->REG_RX_LOGIC58.bit.REG_RF_RX_LNA_HG_IB_BT_7 = 4; // ltnie@2024-11-14
    IP_RFIF->REG_RX_LOGIC59.bit.REG_RF_RX_LNA_HG_IB_WF_5 = 9; // ltnie@2024-11-14
    IP_RFIF->REG_RX_LOGIC59.bit.REG_RF_RX_LNA_HG_IB_WF_6 = 9; // ltnie@2024-11-14
    IP_RFIF->REG_RX_LOGIC59.bit.REG_RF_RX_LNA_HG_IB_WF_7 = 9; // ltnie@2024-11-14
    IP_RFIF->REG_TX_LOGIC9.bit.REG_RF_TX_PA_BIASH_WF_DSSS = 9; // fkxiong@2024-11-14
    IP_RFIF->REG_TX_REG1.bit.RF_TX_PPA_IN_ATT_RES = 0; // leifeng@2025-12-25
    IP_RFIF->REG_TX_DAC_LOGIC0.bit.REG_RFDAC_SRC_10U_TRIM_OFDM = 0; // leifeng@2025-12-25
    IP_RFIF->REG_TX_DAC_LOGIC0.bit.REG_RFDAC_SRC_10U_TRIM_DSSS = 0; // leifeng@2025-12-25
    IP_RFIF->REG_TX_LOGIC14.bit.REG_RF_TX_ABB_TIA_RFB_WF_18 = 5; // leifeng@2025-01-21
    IP_RFIF->REG_TX_LOGIC14.bit.REG_RF_TX_ABB_TIA_RFB_WF_17 = 5; // leifeng@2025-01-21
    IP_RFIF->REG_TX_LOGIC14.bit.REG_RF_TX_ABB_TIA_RFB_WF_16 = 5; // leifeng@2025-01-21
    IP_RFIF->REG_TX_LOGIC13.bit.REG_RF_TX_ABB_TIA_RFB_WF_15 = 5; // leifeng@2025-01-21
    IP_RFIF->REG_TX_LOGIC13.bit.REG_RF_TX_ABB_TIA_RFB_WF_14 = 5; // leifeng@2025-01-21
    IP_RFIF->REG_TX_LOGIC13.bit.REG_RF_TX_ABB_TIA_RFB_WF_13 = 5; // leifeng@2025-01-21
    IP_RFIF->REG_TX_LOGIC13.bit.REG_RF_TX_ABB_TIA_RFB_WF_12 = 5; // leifeng@2025-01-21
    IP_RFIF->REG_TX_LOGIC13.bit.REG_RF_TX_ABB_TIA_RFB_WF_11 = 5; // leifeng@2025-01-21
    IP_RFIF->REG_TX_LOGIC13.bit.REG_RF_TX_ABB_TIA_RFB_WF_10 = 5; // leifeng@2025-01-21
    IP_RFIF->REG_TX_LOGIC13.bit.REG_RF_TX_ABB_TIA_RFB_WF_9 = 5; // leifeng@2025-01-21
    IP_RFIF->REG_TX_LOGIC13.bit.REG_RF_TX_ABB_TIA_RFB_WF_8 = 5; // leifeng@2025-01-21
    IP_RFIF->REG_TX_LOGIC13.bit.REG_RF_TX_ABB_TIA_RFB_WF_7 = 5; // leifeng@2025-01-21
    IP_RFIF->REG_TX_LOGIC13.bit.REG_RF_TX_ABB_TIA_RFB_WF_6 = 5; // leifeng@2025-01-21
    IP_RFIF->REG_TX_LOGIC12.bit.REG_RF_TX_ABB_TIA_RFB_WF_5 = 5; // leifeng@2025-01-21
    IP_RFIF->REG_TX_LOGIC12.bit.REG_RF_TX_ABB_TIA_RFB_WF_4 = 5; // leifeng@2025-01-21
    IP_RFIF->REG_TX_LOGIC12.bit.REG_RF_TX_ABB_TIA_RFB_WF_3 = 5; // leifeng@2025-01-21
    IP_RFIF->REG_TX_LOGIC12.bit.REG_RF_TX_ABB_TIA_RFB_WF_2 = 5; // leifeng@2025-01-21
    IP_RFIF->REG_TX_LOGIC12.bit.REG_RF_TX_ABB_TIA_RFB_WF_1 = 5; // leifeng@2025-01-21
    IP_RFIF->REG_TX_LOGIC12.bit.REG_RF_TX_ABB_TIA_RFB_WF_0 = 5; // leifeng@2025-01-21
    IP_RFIF->REG_TX_LOGIC8.bit.REG_RF_TX_PPA_GAIN_WF_18 = 255; // leifeng@2025-02-11
    IP_RFIF->REG_TX_LOGIC8.bit.REG_RF_TX_PPA_GAIN_WF_17 = 222; // leifeng@2025-02-11
    IP_RFIF->REG_TX_LOGIC8.bit.REG_RF_TX_PPA_GAIN_WF_16 = 210; // leifeng@2025-02-11
    IP_RFIF->REG_TX_LOGIC8.bit.REG_RF_TX_PPA_GAIN_WF_15 = 155; // leifeng@2025-02-11
    IP_RFIF->REG_TX_LOGIC7.bit.REG_RF_TX_PPA_GAIN_WF_14 = 120; // leifeng@2025-02-11
    IP_RFIF->REG_TX_LOGIC7.bit.REG_RF_TX_PPA_GAIN_WF_13 = 95; // leifeng@2025-02-11
    IP_RFIF->REG_TX_LOGIC7.bit.REG_RF_TX_PPA_GAIN_WF_12 = 75; // leifeng@2025-02-11
    IP_RFIF->REG_TX_LOGIC7.bit.REG_RF_TX_PPA_GAIN_WF_11 = 56; // leifeng@2025-02-11
    IP_RFIF->REG_TX_LOGIC6.bit.REG_RF_TX_PPA_GAIN_WF_10 = 45; // leifeng@2025-02-11
    IP_RFIF->REG_TX_LOGIC6.bit.REG_RF_TX_PPA_GAIN_WF_9 = 36; // leifeng@2025-02-11
    IP_RFIF->REG_TX_LOGIC6.bit.REG_RF_TX_PPA_GAIN_WF_8 = 28; // leifeng@2025-02-11
    IP_RFIF->REG_TX_LOGIC6.bit.REG_RF_TX_PPA_GAIN_WF_7 = 23; // leifeng@2025-02-11
    IP_RFIF->REG_TX_LOGIC5.bit.REG_RF_TX_PPA_GAIN_WF_6 = 17; // leifeng@2025-02-11
    IP_RFIF->REG_TX_LOGIC5.bit.REG_RF_TX_PPA_GAIN_WF_5 = 15; // leifeng@2025-02-11
    IP_RFIF->REG_TX_LOGIC5.bit.REG_RF_TX_PPA_GAIN_WF_4 = 11; // leifeng@2025-02-11
    IP_RFIF->REG_TX_LOGIC5.bit.REG_RF_TX_PPA_GAIN_WF_3 = 8; // leifeng@2025-02-11
    IP_RFIF->REG_TX_LOGIC4.bit.REG_RF_TX_PPA_GAIN_WF_2 = 7; // leifeng@2025-02-11
    IP_RFIF->REG_TX_LOGIC4.bit.REG_RF_TX_PPA_GAIN_WF_1 = 5; // leifeng@2025-02-11
    IP_RFIF->REG_TX_LOGIC4.bit.REG_RF_TX_PPA_GAIN_WF_0 = 4; // leifeng@2025-02-11
    IP_RFIF->REG_SX_REG1.bit.RF_SX_PFD_VDDRES = 2; // xyshi1@2024-11-25
    IP_RFIF->REG_SX_REG0.bit.RF_SX_DOUBLER_DELAY = 1; // syhan@2024-12-03
    IP_RFIF->REG_SX_REG0.bit.RF_SX_LDO_OUT = 4; // syhan@2024-12-03
    IP_RFIF->REG_RX_REG3.bit.RF_RX_ABB_1ST_OPA_IBIAS_POW = 4; // ltnie@2024-12-11
    IP_RFIF->REG_TX_LOGIC11.bit.REG_RF_TX_PA_IPTAT_CAS_WF_OFDM = 0; // fkxiong@2024-12-12
    IP_RFIF->REG_TX_LOGIC11.bit.REG_RF_TX_PA_IPTAT_CAS_WF_DSSS = 0; // fkxiong@2024-12-12
    IP_RFIF->REG_TX_LOGIC11.bit.REG_RF_TX_PA_IPTAT_CS_WF_OFDM = 0; // fkxiong@2024-12-12
    IP_RFIF->REG_TX_LOGIC11.bit.REG_RF_TX_PA_IPTAT_CS_WF_DSSS = 0; // fkxiong@2024-12-12
    IP_RFIF->REG_TX_REG1.bit.RF_TX_PA_IPTAT_CAS_BT = 0; // fkxiong@2024-12-12
    IP_RFIF->REG_TX_REG1.bit.RF_TX_PA_IPTAT_CS_BT = 0; // fkxiong@2024-12-12
    IP_RFIF->REG_TX_REG3.bit.RF_TX_ABB_TIA_RFB_BT = 3;
    IP_RFIF->REG_TX_REG3.bit.RF_TX_ABB_TIA_POW = 5; // fkxiong@2024-12-12
    IP_RFIF->REG_TX_LOGIC0.bit.REG_RF_TX_PPA_CAP_SW_WF_0_OFDM = 15; // fkxiong@2025-01-20
    IP_RFIF->REG_TX_LOGIC0.bit.REG_RF_TX_PPA_CAP_SW_WF_1_OFDM = 12; // fkxiong@2025-01-20
    IP_RFIF->REG_TX_LOGIC0.bit.REG_RF_TX_PPA_CAP_SW_WF_2_OFDM = 10; // fkxiong@2025-01-20
    IP_RFIF->REG_TX_LOGIC1.bit.REG_RF_TX_PPA_CAP_SW_BT_0 = 15; // fkxiong@2025-01-20
    IP_RFIF->REG_TX_LOGIC1.bit.REG_RF_TX_PPA_CAP_SW_BT_1 = 12; // fkxiong@2025-01-20
    IP_RFIF->REG_TX_LOGIC1.bit.REG_RF_TX_PPA_CAP_SW_BT_2 = 10; // fkxiong@2025-01-20
    IP_RFIF->REG_TX_LOGIC12.bit.REG_RF_TX_ABB_TIA_CFB_1_OFDM =7; // fkxiong@2026-11-17
    /* Following code piece is generated from Arcs_D0_POR.xls (modem, register/bt_modem_reg.h) */
    /* Following code piece is generated from Arcs_D0_POR.xls (link, register/ble_reg.h) */
    /* Following code piece is generated from Arcs_D0_POR.xls (aon_ctrl, register/aon_ctrl_reg.h) */
    IP_AON_CTRL->REG_XO24M_CTRL.bit.XO24M_IBIT = 4; // xyshi1@2026-04-03
    IP_AON_CTRL->REG_XO24M_CTRL.bit.XO24M_LDO_OUT = 3; //xiaoyang @2026-04-03
    /* Following code piece is generated from Arcs_D0_POR.xls (CMN_SYSCFG, register/cmn_syscfg_reg.h) */
    IP_CMN_SYS->REG_SYS_EFUSE_SEL.bit.LDEFU_RF_TX_PA_BIASL_WF = 1; // fkxiong@2025-03-24
    IP_CMN_SYS->REG_SYS_EFUSE_SEL.bit.LDEFU_RF_TX_PPA_CAP_SW_BT = 1; // fkxiong@2025-03-24
    IP_CMN_SYS->REG_SYS_EFUSE_SEL.bit.LDEFU_RF_TX_PPA_CAP_SW_WF = 1; // fkxiong@2025-03-24
    IP_CMN_SYS->REG_SYS_EFUSE_SEL.bit.LDEFU_RF_TX_PA_CAP_SW_BT = 1; // fkxiong@2025-03-24
    IP_CMN_SYS->REG_SYS_EFUSE_SEL.bit.LDEFU_RF_TX_PA_CAP_SW_WF = 1; // fkxiong@2025-03-24
    IP_CMN_SYS->REG_SYS_EFUSE_SEL.bit.LDEFU_RFDAC_SRC_10U_TRIM = 1; // fkxiong@2025-03-24
    IP_CMN_SYS->REG_SYS_EFUSE_SEL.bit.LDEFU_RF_RX_LNA_CLOAD_WF = 1; // ltnie@2025-03-24
    IP_CMN_SYS->REG_SYS_EFUSE_SEL.bit.LDEFU_RF_RX_LNA_CLOAD_BT = 1; // ltnie@2025-03-24
    IP_CMN_SYS->REG_SYS_EFUSE_SEL.bit.LDEFU_ADDA_LDOANA_OUT = 1; // haochen@2025-03-24
    IP_CMN_SYS->REG_SYS_EFUSE_SEL.bit.LDEFU_ADDA_LDODIG_OUT = 1; // haochen@2025-03-24
    /* Following code piece is generated from Arcs_D0_POR.xls (CMN_BUSCFG, register/cmn_buscfg_reg.h) */
    IP_SYSNODEF->REG_SYSPLL_CFG2.bit.SYSPLL_VCO_LDO_OUT = 5; // xyshi1@2024-11-14
    IP_SYSNODEF->REG_SYSPLL_CFG1.bit.SYSPLL_VCO_KVCO = 7; // xyshi1@2024-11-25
    IP_SYSNODEF->REG_SYSPLL_CFG1.bit.SYSPLL_POSTDIV_PERI_DIV_SEL = 3; // xyshi1@2024-11-25
    /* Following code piece is generated from Arcs_D0_POR.xls (core_iomux, register/core_iomux_reg.h) */
    IP_CMN_IOMUX->REG_PAD_FLASHIO_00.bit.PAD_FLASHIO_00_DRV = 1; // ltnie@2025-02-05
    IP_CMN_IOMUX->REG_PAD_FLASHIO_01.bit.PAD_FLASHIO_01_DRV = 1; // ltnie@2025-02-05
    IP_CMN_IOMUX->REG_PAD_FLASHIO_02.bit.PAD_FLASHIO_02_DRV = 1; // ltnie@2025-02-05
    IP_CMN_IOMUX->REG_PAD_FLASHIO_03.bit.PAD_FLASHIO_03_DRV = 1; // ltnie@2025-02-05
    IP_CMN_IOMUX->REG_PAD_FLASHIO_04.bit.PAD_FLASHIO_04_DRV = 1; // ltnie@2025-02-05
    IP_CMN_IOMUX->REG_PAD_FLASHIO_05.bit.PAD_FLASHIO_05_DRV = 1; // ltnie@2025-02-05
}

void rf_update_ppa_gain()
{
    for (int i = 0; i < 19; i++) {
        rf_set_wf_ppa_gain(i, g_wf_ppa_gain_table[i]);
    }
}

#if defined(RF_PPA_GAIN_SCALE_BY_POWER_OFFSET)
/*
 * 将以0.25dB步进（S6.2格式）的 dB 值转换为线性值（Q4.10格式）。
 * 仅支持正dB，线性值 = (linear_one_db)^(整数部分) * (linear_quarter_db)^(小数部分)；
 *     linear_quarter_db = 1054  (Q4.10)
 *     linear_one_db     = 1149  (Q4.10)
 */
int16_t db_to_linear_fixed(int8_t db_fixed)
{
    int16_t linear_quarter_db = 1054;  // Q4.10：0.25 dB对应值
    int16_t linear_one_db     = 1149;  // Q4.10：1 dB对应值
    // 分解 S6.2格式：整数部分（单位 dB）和小数部分（单位0.25 dB）
    int8_t int_part = db_fixed >> 2;       // 整数部分 dB
    int8_t frac_part = db_fixed & 0x3;     // 小数部分 (0~3，对应0~0.75dB)
    int16_t result = 1024;  // Q4.10中的1.0

    for (int8_t i = 0; i < int_part; i++)
        result = FIXED_MULT(result, linear_one_db, 10);
    for (int8_t i = 0; i < frac_part; i++)
        result = FIXED_MULT(result, linear_quarter_db, 10);
    return result;
}

void rf_scale_ppa_gain(void)
{
    int8_t power_offset = IP_NEW_DFE->REG_TPC_CTRL_COMMON.bit.CFG_TPC_PWR_OFFSET;
    int8_t power_max = IP_NEW_DFE->REG_TPC_CTRL_COMMON.bit.CFG_TPC_MAX_POWER;
    int8_t power_sat_thd = power_max - (dpd_cfg_table[DPD_COMP_TABLE_CNT-1].tssi << 2);

    //RF_LOGI("rf_scale_ppa_gain: offset=%d, max=%d, sat_thd=%d\n", power_offset, power_max, power_sat_thd);
    if (power_offset <= power_sat_thd) {
        rf_update_ppa_gain();
        return;
    }
    IP_NEW_DFE->REG_TPC_CTRL_COMMON.bit.CFG_TPC_PWR_OFFSET = power_sat_thd;
    power_offset -= power_sat_thd;
    for (int i = 0; i < 19; i++) {
        int16_t new_gain = FIXED_MULT(g_wf_ppa_gain_table[i], db_to_linear_fixed(power_offset), 10);
        if (new_gain > 255)
            new_gain = 255;
        rf_set_wf_ppa_gain(i, (uint8_t)new_gain);
    }
}
#endif

void rf_load_mfg_cali_goldden()
{
#if RF_BOARD_VER == 2 // OTA mode for 淘云DVT2
    IP_AON_CTRL->REG_AON_FRC_CTRL0.bit.XO24M_CAP_FRC_REG = 0;
    IP_RFIF->REG_TX_LOGIC0.bit.REG_RF_TX_PPA_CAP_SW_WF_0_OFDM = 15;
    IP_RFIF->REG_TX_LOGIC0.bit.REG_RF_TX_PPA_CAP_SW_WF_1_OFDM = 12;
    IP_RFIF->REG_TX_LOGIC0.bit.REG_RF_TX_PPA_CAP_SW_WF_2_OFDM = 8;
    IP_RFIF->REG_TX_LOGIC0.bit.REG_RF_TX_PPA_CAP_SW_WF_0_DSSS = 15;
    IP_RFIF->REG_TX_LOGIC0.bit.REG_RF_TX_PPA_CAP_SW_WF_1_DSSS = 12;
    IP_RFIF->REG_TX_LOGIC1.bit.REG_RF_TX_PPA_CAP_SW_WF_2_DSSS = 8;
    IP_RFIF->REG_TX_LOGIC1.bit.REG_RF_TX_PPA_CAP_SW_BT_0 = 15;
    IP_RFIF->REG_TX_LOGIC1.bit.REG_RF_TX_PPA_CAP_SW_BT_1 = 12;
    IP_RFIF->REG_TX_LOGIC1.bit.REG_RF_TX_PPA_CAP_SW_BT_2 = 8;
    IP_RFIF->REG_TX_LOGIC11.bit.REG_RF_TX_PA_CAP_SW_WF_2_OFDM = 20;
    IP_RFIF->REG_TX_LOGIC11.bit.REG_RF_TX_PA_CAP_SW_WF_2_DSSS = 20;
    IP_RFIF->REG_TX_LOGIC10.bit.REG_RF_TX_PA_CAP_SW_BT_2 = 20;
    IP_RFIF->REG_TX_REG1.bit.RF_TX_PPA_IN_ATT_RES = 2;
    IP_RFIF->REG_TX_DAC_LOGIC0.bit.REG_RFDAC_SRC_10U_TRIM_OFDM = 30;
    IP_RFIF->REG_TX_DAC_LOGIC0.bit.REG_RFDAC_SRC_10U_TRIM_DSSS = 30;
#elif RF_BOARD_VER == 4 // Aopu module
    IP_AON_CTRL->REG_AON_FRC_CTRL0.bit.XO24M_CAP_FRC_REG = 7;
    IP_RFIF->REG_TX_LOGIC0.bit.REG_RF_TX_PPA_CAP_SW_WF_0_OFDM = 13;
    IP_RFIF->REG_TX_LOGIC0.bit.REG_RF_TX_PPA_CAP_SW_WF_1_OFDM = 12;
    IP_RFIF->REG_TX_LOGIC0.bit.REG_RF_TX_PPA_CAP_SW_WF_2_OFDM = 10;
    IP_RFIF->REG_TX_LOGIC0.bit.REG_RF_TX_PPA_CAP_SW_WF_0_DSSS = 13;
    IP_RFIF->REG_TX_LOGIC0.bit.REG_RF_TX_PPA_CAP_SW_WF_1_DSSS = 12;
    IP_RFIF->REG_TX_LOGIC1.bit.REG_RF_TX_PPA_CAP_SW_WF_2_DSSS = 10;
    IP_RFIF->REG_TX_LOGIC1.bit.REG_RF_TX_PPA_CAP_SW_BT_0 = 13;
    IP_RFIF->REG_TX_LOGIC1.bit.REG_RF_TX_PPA_CAP_SW_BT_1 = 12;
    IP_RFIF->REG_TX_LOGIC1.bit.REG_RF_TX_PPA_CAP_SW_BT_2 = 10;
#endif
}

void rf_set_ppa_gain_by_idx(uint32_t base_addr, uint8_t byte_pos, uint8_t index, uint8_t ppa_val)
{
    uint8_t offset = byte_pos >> 2;
    uint32_t addr = base_addr + (offset << 2);
    uint32_t rdata = MEM_RD32(addr);
    uint8_t lsf = (3 - (byte_pos & 0x3)) << 3;
    uint32_t mask = 0xff << lsf;
    uint32_t val = ppa_val << lsf;
    uint32_t wdata = (rdata & (~mask)) | val;

    MEM_WR32(addr, wdata);
}

uint8_t rf_get_ppa_gain_by_idx(uint32_t base_addr, uint8_t byte_pos, uint8_t index)
{
    uint8_t offset = byte_pos >> 2;
    uint32_t addr = base_addr + (offset << 2);
    uint32_t rdata = MEM_RD32(addr);
    uint8_t rsf = (3 - (byte_pos & 0x3)) << 3;

    return (uint8_t)(rdata >> rsf);
}

void rf_set_wf_ppa_gain_by_idx(uint32_t base_addr, uint8_t index, uint8_t ppa_val)
{
    uint8_t byte_pos = index + 1;
    rf_set_ppa_gain_by_idx(base_addr, byte_pos, index, ppa_val);
}

uint8_t rf_get_wf_ppa_gain_by_idx(uint32_t base_addr, uint8_t index)
{
    uint8_t byte_pos = index + 1;
    return (rf_get_ppa_gain_by_idx(base_addr, byte_pos, index));
}

static void rf_set_wf_ppa_gain(uint8_t index, uint8_t ppa_val)
{
    if (index >= 19)
        RF_LOGE("invalid wf ppa gain idx(%d)\n", index);
    else
        rf_set_wf_ppa_gain_by_idx(RF_PPA_GAIN_WF_BASE_ADDR, index, ppa_val);
}

uint8_t rf_get_wf_ppa_gain(uint8_t index)
{
    if (index >= 19) {
        RF_LOGE("invalid wf ppa gain idx(%d)\n", index);
        return 0;
    }
    else {
        return rf_get_wf_ppa_gain_by_idx(RF_PPA_GAIN_WF_BASE_ADDR, index);
    }
}

void rf_set_bt_ppa_gain_by_idx(uint32_t base_addr, uint8_t index, uint8_t ppa_val)
{
    uint8_t byte_pos = index + 3;
    rf_set_ppa_gain_by_idx(base_addr, byte_pos, index, ppa_val);
}

uint8_t rf_get_bt_ppa_gain_by_idx(uint32_t base_addr, uint8_t index)
{
    uint8_t byte_pos = index + 3;
    return (rf_get_ppa_gain_by_idx(base_addr, byte_pos, index));
}

void rf_set_bt_ppa_gain(uint8_t index, uint8_t ppa_val)
{
    if (index >= 8)
        RF_LOGE("invalid bt ppa gain idx(%d)\n", index);
    else if (index == 5)
        RFIF->REG_TX_LOGIC3.bit.REG_RF_TX_PPA_GAIN_BT_5 = ppa_val;
    else if (index == 6)
        RFIF->REG_TX_LOGIC3.bit.REG_RF_TX_PPA_GAIN_BT_6 = ppa_val;
    else if (index == 7)
        RFIF->REG_TX_LOGIC3.bit.REG_RF_TX_PPA_GAIN_BT_7 = ppa_val;
    else
        rf_set_bt_ppa_gain_by_idx(RF_PPA_GAIN_BT_BASE_ADDR, index, ppa_val);
}

uint8_t rf_get_bt_ppa_gain(uint8_t index)
{
    if (index >= 8) {
        RF_LOGE("invalid bt ppa gain idx(%d)\n", index);
        return 0;
    }
    else if (index == 7) {
        return RFIF->REG_TX_LOGIC3.bit.REG_RF_TX_PPA_GAIN_BT_7;
    }
    else if (index == 6) {
        return RFIF->REG_TX_LOGIC3.bit.REG_RF_TX_PPA_GAIN_BT_6;
    }
    else if (index == 5) {
        return RFIF->REG_TX_LOGIC3.bit.REG_RF_TX_PPA_GAIN_BT_5;
    }
    else {
        return rf_get_bt_ppa_gain_by_idx(RF_PPA_GAIN_BT_BASE_ADDR, index);
    }
}

void rf_set_wf_dig_gain_by_idx(uint32_t base_addr, uint8_t index, uint16_t dig_val)
{
    uint8_t offset = index >> 1;
    uint32_t addr = base_addr + (offset << 2);
    uint32_t rdata = MEM_RD32(addr);
    uint8_t lsf = (index & 0x1) << 4;
    uint32_t mask = 0xfff << lsf;
    uint32_t val = dig_val << lsf;
    uint32_t wdata = (rdata & (~mask)) | val;
    MEM_WR32(addr, wdata);
}

uint16_t rf_get_wf_dig_gain_by_idx(uint32_t base_addr, uint8_t index)
{
    uint8_t offset = index >> 1;
    uint32_t addr = base_addr + (offset << 2);
    uint32_t rdata = MEM_RD32(addr);
    uint8_t rsf = (index & 0x1) << 4;
    //RF_LOGD("get dig gain addr 0x%x, rdata 0x%x, rsf=%d\n", addr, rdata, rsf);
    return (uint16_t)(rdata >> rsf);
}

void rf_set_wf_dig_gain(uint8_t index, uint16_t dig_val)
{
    if (index >= 19)
        RF_LOGE("invalid wf dig gain idx(%d)\n", index);
    else
        rf_set_wf_dig_gain_by_idx(RF_DIG_GAIN_WF_BASE_ADDR, index, dig_val);
}

uint16_t rf_get_wf_dig_gain(uint8_t index)
{
    if (index >= 19) {
        RF_LOGE("invalid wf dig gain idx(%d)\n", index);
        return 0;
    }
    else {
        return rf_get_wf_dig_gain_by_idx(RF_DIG_GAIN_WF_BASE_ADDR, index);
    }
}

void rf_set_wf_abb_gain(uint8_t index, uint8_t abb_val)
{
    if (index >= 19)
        RF_LOGE("invalid wf abb gain idx(%d)\n", index);
    else if (abb_val >= 8)
        RF_LOGE("invalid wf abb value(%d)\n", abb_val);
    else if (index == 18)
        RFIF->REG_TX_LOGIC14.bit.REG_RF_TX_ABB_TIA_RFB_WF_18 = abb_val;
    else if (index == 17)
        RFIF->REG_TX_LOGIC14.bit.REG_RF_TX_ABB_TIA_RFB_WF_17 = abb_val;
    else if (index == 16)
        RFIF->REG_TX_LOGIC14.bit.REG_RF_TX_ABB_TIA_RFB_WF_16 = abb_val;
    else if (index == 15)
        RFIF->REG_TX_LOGIC13.bit.REG_RF_TX_ABB_TIA_RFB_WF_15 = abb_val;
    else if (index == 14)
        RFIF->REG_TX_LOGIC13.bit.REG_RF_TX_ABB_TIA_RFB_WF_14 = abb_val;
    else if (index == 13)
        RFIF->REG_TX_LOGIC13.bit.REG_RF_TX_ABB_TIA_RFB_WF_13 = abb_val;
    else if (index == 12)
        RFIF->REG_TX_LOGIC13.bit.REG_RF_TX_ABB_TIA_RFB_WF_12 = abb_val;
    else if (index == 11)
        RFIF->REG_TX_LOGIC13.bit.REG_RF_TX_ABB_TIA_RFB_WF_11 = abb_val;
    else if (index == 10)
        RFIF->REG_TX_LOGIC13.bit.REG_RF_TX_ABB_TIA_RFB_WF_10 = abb_val;
    else if (index == 9)
        RFIF->REG_TX_LOGIC13.bit.REG_RF_TX_ABB_TIA_RFB_WF_9 = abb_val;
    else if (index == 8)
        RFIF->REG_TX_LOGIC13.bit.REG_RF_TX_ABB_TIA_RFB_WF_8 = abb_val;
    else if (index == 7)
        RFIF->REG_TX_LOGIC13.bit.REG_RF_TX_ABB_TIA_RFB_WF_7 = abb_val;
    else if (index == 6)
        RFIF->REG_TX_LOGIC13.bit.REG_RF_TX_ABB_TIA_RFB_WF_6 = abb_val;
    else if (index == 5)
        RFIF->REG_TX_LOGIC12.bit.REG_RF_TX_ABB_TIA_RFB_WF_5 = abb_val;
    else if (index == 4)
        RFIF->REG_TX_LOGIC12.bit.REG_RF_TX_ABB_TIA_RFB_WF_4 = abb_val;
    else if (index == 3)
        RFIF->REG_TX_LOGIC12.bit.REG_RF_TX_ABB_TIA_RFB_WF_3 = abb_val;
    else if (index == 2)
        RFIF->REG_TX_LOGIC12.bit.REG_RF_TX_ABB_TIA_RFB_WF_2 = abb_val;
    else if (index == 1)
        RFIF->REG_TX_LOGIC12.bit.REG_RF_TX_ABB_TIA_RFB_WF_1 = abb_val;
    else if (index == 0)
        RFIF->REG_TX_LOGIC12.bit.REG_RF_TX_ABB_TIA_RFB_WF_0 = abb_val;
}

uint8_t rf_get_wf_abb_gain(uint8_t index)
{
    if (index >= 19) {
        RF_LOGE("invalid wf abb gain idx(%d)\n", index);
        return -1;
    }
    else if (index == 0)
        return RFIF->REG_TX_LOGIC12.bit.REG_RF_TX_ABB_TIA_RFB_WF_0;
    else if (index == 1)
        return RFIF->REG_TX_LOGIC12.bit.REG_RF_TX_ABB_TIA_RFB_WF_1;
    else if (index == 2)
        return RFIF->REG_TX_LOGIC12.bit.REG_RF_TX_ABB_TIA_RFB_WF_2;
    else if (index == 3)
        return RFIF->REG_TX_LOGIC12.bit.REG_RF_TX_ABB_TIA_RFB_WF_3;
    else if (index == 4)
        return RFIF->REG_TX_LOGIC12.bit.REG_RF_TX_ABB_TIA_RFB_WF_4;
    else if (index == 5)
        return RFIF->REG_TX_LOGIC12.bit.REG_RF_TX_ABB_TIA_RFB_WF_5;
    else if (index == 6)
        return RFIF->REG_TX_LOGIC13.bit.REG_RF_TX_ABB_TIA_RFB_WF_6;
    else if (index == 7)
        return RFIF->REG_TX_LOGIC13.bit.REG_RF_TX_ABB_TIA_RFB_WF_7;
    else if (index == 8)
        return RFIF->REG_TX_LOGIC13.bit.REG_RF_TX_ABB_TIA_RFB_WF_8;
    else if (index == 9)
        return RFIF->REG_TX_LOGIC13.bit.REG_RF_TX_ABB_TIA_RFB_WF_9;
    else if (index == 10)
        return RFIF->REG_TX_LOGIC13.bit.REG_RF_TX_ABB_TIA_RFB_WF_10;
    else if (index == 11)
        return RFIF->REG_TX_LOGIC13.bit.REG_RF_TX_ABB_TIA_RFB_WF_11;
    else if (index == 12)
        return RFIF->REG_TX_LOGIC13.bit.REG_RF_TX_ABB_TIA_RFB_WF_12;
    else if (index == 13)
        return RFIF->REG_TX_LOGIC13.bit.REG_RF_TX_ABB_TIA_RFB_WF_13;
    else if (index == 14)
        return RFIF->REG_TX_LOGIC13.bit.REG_RF_TX_ABB_TIA_RFB_WF_14;
    else if (index == 15)
        return RFIF->REG_TX_LOGIC13.bit.REG_RF_TX_ABB_TIA_RFB_WF_15;
    else if (index == 16)
        return RFIF->REG_TX_LOGIC14.bit.REG_RF_TX_ABB_TIA_RFB_WF_16;
    else if (index == 17)
        return RFIF->REG_TX_LOGIC14.bit.REG_RF_TX_ABB_TIA_RFB_WF_17;
    else if (index == 18)
        return RFIF->REG_TX_LOGIC14.bit.REG_RF_TX_ABB_TIA_RFB_WF_18;
    return -1;
}

void rf_load_nv_config(void)
{
#if 0
    volatile uint32_t *p_flash_head_flag = (volatile uint32_t *)FLASH_NV_BASE_ADDR;
    volatile uint8_t pa_bias = *(volatile uint8_t *)(FLASH_NV_BASE_ADDR+6);
    volatile uint8_t *p_ppa_cfg = (volatile uint8_t *)(FLASH_NV_BASE_ADDR+8);
    uint8_t i;

    if (*p_flash_head_flag == 0xdeccbbaa) {
        if (pa_bias != 0xff) {
            IP_RFIF->REG_TX_DAC_REG0.bit.RFDAC_SRC_10U_TRIM = READ8_F(4);
            IP_RFIF->REG_TX_REG3.bit.RF_TX_ABB_TIA_RFB_WF = READ8_F(5);
            IP_RFIF->REG_TX_REG1.bit.RF_TX_PA_BIASL_WF = READ8_F(6);
            IP_RFIF->REG_TX_REG0.bit.RF_TX_PPA_BIASL_WF = READ8_F(7);
        }
        for (i = 0; i < 24; i++) {
            rf_set_wf_ppa_gain(i, p_ppa_cfg[i]);
        }
    }
#endif
}

void rf_delay_config(uint32_t cmn_peri_clk)
{
    cmn_peri_clk = cmn_peri_clk / 1000;

    IP_RFIF->REG_DELAY_CTRL0.bit.DELAY1 = RFIF_DELAY1_US * cmn_peri_clk / 1000000;
    IP_RFIF->REG_DELAY_CTRL1.bit.DELAY2 = RFIF_DELAY2_US * cmn_peri_clk / 1000000;
    IP_RFIF->REG_DELAY_CTRL1.bit.DELAY3 = RFIF_DELAY3_US * cmn_peri_clk / 1000000;
    IP_RFIF->REG_DELAY_CTRL1.bit.DELAY4 = RFIF_DELAY4_US * cmn_peri_clk / 1000000;
    IP_RFIF->REG_DELAY_CTRL1.bit.DELAY5 = RFIF_DELAY5_US * cmn_peri_clk / 1000000;
    IP_RFIF->REG_DELAY_CTRL2.bit.DELAY7 = RFIF_DELAY7_US * cmn_peri_clk / 1000000;
    IP_RFIF->REG_DELAY_CTRL2.bit.DELAY8 = RFIF_DELAY8_US * cmn_peri_clk / 1000000;
    IP_RFIF->REG_DELAY_CTRL2.bit.DELAY9 = RFIF_DELAY9_US * cmn_peri_clk / 1000000;
}

void rf_war_config(void)
{
    IP_RFIF->REG_LOGEN_LOGIC0.bit.REG_RF_LOGEN_BUF_RX_EN = 0x1;  // 1 bits
    IP_RFIF->REG_LOGEN_LOGIC0.bit.RF_LOGEN_BUF_RX_EN_FORCE = 0x1;  // 1 bits
#if 0 //Note: only use in RF Tx Performance test
    IP_RFIF->REG_TX_LOGIC9.bit.REG_RF_TX_PA_EN = 0x1; // 1 bits
    IP_RFIF->REG_TX_LOGIC9.bit.RF_TX_PA_EN_FORCE = 0x1;  // 1 bits
#endif
}

#if RF_BOARD_VER == 2 //Taoyun
/* Runtime-overridable WF temperature compensation table.
 * Kept writable (non-const) so rf_temp_reg_map_set() can replace it at runtime
 * (e.g. from NV/flash). Row count is fixed per board type; temp2idx derives it
 * via sizeof. New data must follow this board's TEMP_BOTTOM/TEMP_STEP grid. */
static int8_t temp_reg_map[][TEMP_REG_NUM] =
{
    /* (-oo, -35) */ {30, 7},
    /* [-35, -25) */ {30, 7},
    /* [-25, -15) */ {30, 6},
    /* [-15, -05) */ {30, 6},
    /* [-05, +05) */ {30, 4},
    /* [+05, +15) */ {0, 4},
    /* [+15, +25) */ {30, 3},
    /* [+25, +35) */ {30, 2},
    /* [+35, +45) */ {30, 1},
    /* [+45, +55) */ {0, 0},
    /* [+55, +65) */ {4, 0},
    /* [+65, +75) */ {8, 0},
    /* [+75, +85) */ {12, 0},
    /* [+85, +95) */ {15, 0},
    /* [+95, +oo) */ {15, 0},
};
#else
static int8_t temp_reg_map[][TEMP_REG_NUM] =
{
    /* (-oo,  -25)  */ {27, 11},
    /* [-25,  -15)  */ {29, 11},
    /* [-15,  -05)  */ {0, 11},
    /* [-05,  +05)  */ {0, 9},
    /* [+05,  +15)  */ {0, 7},
    /* [+15,  +25)  */ {0, 5},
    /* [+25,  +35)  */ {0, 2},
    /* [+35,  +45)  */ {0, 1},
    /* [+45,  +55)  */ {2, 0},
    /* [+55,  +65)  */ {4, 0},
    /* [+65,  +75)  */ {6, -1},
    /* [+75,  +85)  */ {8, -2},
    /* [+85,  +95)  */ {10, -3},
    /* [+95,  +105) */ {12, -4},
    /* [+105, +115) */ {14, -5},
    /* [+115, +125) */ {15, -7},
    /* [+125, +oo)  */ {15, -8}
};

/* BT TX power temperature compensation: {RF_TX_ABB_TIA_RFB_BT, RF_TX_PPA_BIASL_BT}
 * Runtime-overridable via rf_temp_reg_bt_map_set(); shares tbl_idx with
 * temp_reg_map, so row count / grid must match. */
static int8_t temp_reg_bt_map[][2] =
{
    /* (-oo,  -25)  */ {2, 7},
    /* [-25,  -15)  */ {2, 7},
    /* [-15,  -05)  */ {2, 7},
    /* [-05,  +05)  */ {3, 5},
    /* [+05,  +15)  */ {3, 5},
    /* [+15,  +25)  */ {3, 5},
    /* [+25,  +35)  */ {3, 6},
    /* [+35,  +45)  */ {3, 6},
    /* [+45,  +55)  */ {3, 7},
    /* [+55,  +65)  */ {3, 7},
    /* [+65,  +75)  */ {3, 7},
    /* [+75,  +85)  */ {3, 8},
    /* [+85,  +95)  */ {3, 8},
    /* [+95,  +105) */ {3, 9},
    /* [+105, +115) */ {4, 7},
    /* [+115, +125) */ {4, 7},
    /* [+125, +oo)  */ {4, 7}
};
#endif
#if 0 //#else
static int8_t temp_reg_map[][TEMP_REG_NUM] =
{
    /* (-oo,  -35)  */ {0, 7},
    /* [-35,  -25)  */ {0, 6},
    /* [-25,  -15)  */ {0, 5},
    /* [-15,  -05)  */ {0, 4},
    /* [-05,  +05)  */ {0, 3},
    /* [+05,  +15)  */ {0, 2},
    /* [+15,  +25)  */ {0, 1},
    /* [+25,  +35)  */ {0, 0},
    /* [+35,  +45)  */ {0, 0},
    /* [+45,  +55)  */ {2, 0},
    /* [+55,  +65)  */ {4, 0},
    /* [+65,  +75)  */ {6, 0},
    /* [+75,  +85)  */ {8, 0},
    /* [+85,  +95)  */ {10, 0},
    /* [+95,  +105) */ {12, 0},
    /* [+105, +115) */ {14, 0},
    /* [+115, +oo)  */ {15, 0}
};
#endif

static inline uint32_t temp2idx(int32_t temp)
{
    uint32_t max_idx = sizeof(temp_reg_map) / sizeof(temp_reg_map[0]) - 1;
    if (temp < (int32_t)TEMP_BOTTOM) {
        return 0;
    } else if (temp >= (int32_t)TEMP_BOTTOM + (int32_t)(max_idx - 1) * (int32_t)TEMP_STEP) {
        return max_idx;
    } else {
        return ((temp - TEMP_BOTTOM) / TEMP_STEP + 1);
    }
}

/* ---- Runtime override API for temp_reg_map / temp_reg_bt_map ----
 * Row count is board-locked (derived via sizeof); setters only accept the
 * same row count. New data must follow the current board's TEMP_BOTTOM/TEMP_STEP
 * grid. After overriding, caller should replay POR (ls_temp_rf_por_config) so
 * the new table takes effect immediately. Returns 0 on success, -1 on bad args. */
int rf_temp_reg_map_set(const int8_t (*rows)[2], uint8_t row_cnt)
{
    uint8_t expect = (uint8_t)(sizeof(temp_reg_map) / sizeof(temp_reg_map[0]));
    if (!rows || row_cnt != expect)
        return -1;
    memcpy(temp_reg_map, rows, sizeof(temp_reg_map));
    return 0;
}

int rf_temp_reg_map_set_row(uint8_t idx, int8_t c0, int8_t c1)
{
    if (idx >= (uint8_t)(sizeof(temp_reg_map) / sizeof(temp_reg_map[0])))
        return -1;
    temp_reg_map[idx][0] = c0;
    temp_reg_map[idx][1] = c1;
    return 0;
}

int rf_temp_reg_bt_map_set(const int8_t (*rows)[2], uint8_t row_cnt)
{
#if RF_BOARD_VER != 2
    uint8_t expect = (uint8_t)(sizeof(temp_reg_bt_map) / sizeof(temp_reg_bt_map[0]));
    if (!rows || row_cnt != expect)
        return -1;
    memcpy(temp_reg_bt_map, rows, sizeof(temp_reg_bt_map));
    return 0;
#else
    (void)rows; (void)row_cnt;
    return -1;
#endif
}

int rf_temp_reg_bt_map_set_row(uint8_t idx, int8_t c0, int8_t c1)
{
#if RF_BOARD_VER != 2
    if (idx >= (uint8_t)(sizeof(temp_reg_bt_map) / sizeof(temp_reg_bt_map[0])))
        return -1;
    temp_reg_bt_map[idx][0] = c0;
    temp_reg_bt_map[idx][1] = c1;
    return 0;
#else
    (void)idx; (void)c0; (void)c1;
    return -1;
#endif
}

/* Apply compile-time single-row overrides from Makefile
 * (CFG_TEMP_REG_MAP_ROW_<idx> = c0,c1). Each set macro expands to "c0,c1";
 * the helper below takes a 2-element array so the macro can be passed as a
 * compound literal. Called from nv_fixzone_apply_temp_reg_map() as the golden
 * fallback when NV has no table. No-op when no row macros are defined.
 * RF_BOARD_VER==2 never reaches here: nv_fixzone_apply_temp_reg_map() is
 * guarded by #if, so this function is not called on that board. */
#if defined(TEMP_REG_MAP_ROW_0)  \
 || defined(TEMP_REG_MAP_ROW_1)  \
 || defined(TEMP_REG_MAP_ROW_2)  \
 || defined(TEMP_REG_MAP_ROW_3)  \
 || defined(TEMP_REG_MAP_ROW_4)  \
 || defined(TEMP_REG_MAP_ROW_5)  \
 || defined(TEMP_REG_MAP_ROW_6)  \
 || defined(TEMP_REG_MAP_ROW_7)  \
 || defined(TEMP_REG_MAP_ROW_8)  \
 || defined(TEMP_REG_MAP_ROW_9)  \
 || defined(TEMP_REG_MAP_ROW_10) \
 || defined(TEMP_REG_MAP_ROW_11) \
 || defined(TEMP_REG_MAP_ROW_12) \
 || defined(TEMP_REG_MAP_ROW_13) \
 || defined(TEMP_REG_MAP_ROW_14) \
 || defined(TEMP_REG_MAP_ROW_15) \
 || defined(TEMP_REG_MAP_ROW_16) \
 || defined(TEMP_REG_MAP_ROW_17) \
 || defined(TEMP_REG_MAP_ROW_18) \
 || defined(TEMP_REG_MAP_ROW_19) \
 || defined(TEMP_REG_MAP_ROW_20)
#define _RF_TEMP_REG_MAP_APPLY_ROW(N) \
    do { if (rf_temp_reg_map_set_row((uint8_t)(N), \
            (int8_t)((const int8_t[]){TEMP_REG_MAP_ROW_##N})[0], \
            (int8_t)((const int8_t[]){TEMP_REG_MAP_ROW_##N})[1]) != 0) { \
            RF_LOGW("temp_reg_map row %d override out of range, skipped\n", (N)); \
        } } while (0)
#else
#define _RF_TEMP_REG_MAP_APPLY_ROW(N)  ((void)0)
#endif

void rf_temp_reg_map_apply_overrides(void)
{
#ifdef TEMP_REG_MAP_ROW_0
    _RF_TEMP_REG_MAP_APPLY_ROW(0);
#endif
#ifdef TEMP_REG_MAP_ROW_1
    _RF_TEMP_REG_MAP_APPLY_ROW(1);
#endif
#ifdef TEMP_REG_MAP_ROW_2
    _RF_TEMP_REG_MAP_APPLY_ROW(2);
#endif
#ifdef TEMP_REG_MAP_ROW_3
    _RF_TEMP_REG_MAP_APPLY_ROW(3);
#endif
#ifdef TEMP_REG_MAP_ROW_4
    _RF_TEMP_REG_MAP_APPLY_ROW(4);
#endif
#ifdef TEMP_REG_MAP_ROW_5
    _RF_TEMP_REG_MAP_APPLY_ROW(5);
#endif
#ifdef TEMP_REG_MAP_ROW_6
    _RF_TEMP_REG_MAP_APPLY_ROW(6);
#endif
#ifdef TEMP_REG_MAP_ROW_7
    _RF_TEMP_REG_MAP_APPLY_ROW(7);
#endif
#ifdef TEMP_REG_MAP_ROW_8
    _RF_TEMP_REG_MAP_APPLY_ROW(8);
#endif
#ifdef TEMP_REG_MAP_ROW_9
    _RF_TEMP_REG_MAP_APPLY_ROW(9);
#endif
#ifdef TEMP_REG_MAP_ROW_10
    _RF_TEMP_REG_MAP_APPLY_ROW(10);
#endif
#ifdef TEMP_REG_MAP_ROW_11
    _RF_TEMP_REG_MAP_APPLY_ROW(11);
#endif
#ifdef TEMP_REG_MAP_ROW_12
    _RF_TEMP_REG_MAP_APPLY_ROW(12);
#endif
#ifdef TEMP_REG_MAP_ROW_13
    _RF_TEMP_REG_MAP_APPLY_ROW(13);
#endif
#ifdef TEMP_REG_MAP_ROW_14
    _RF_TEMP_REG_MAP_APPLY_ROW(14);
#endif
#ifdef TEMP_REG_MAP_ROW_15
    _RF_TEMP_REG_MAP_APPLY_ROW(15);
#endif
#ifdef TEMP_REG_MAP_ROW_16
    _RF_TEMP_REG_MAP_APPLY_ROW(16);
#endif
#ifdef TEMP_REG_MAP_ROW_17
    _RF_TEMP_REG_MAP_APPLY_ROW(17);
#endif
#ifdef TEMP_REG_MAP_ROW_18
    _RF_TEMP_REG_MAP_APPLY_ROW(18);
#endif
#ifdef TEMP_REG_MAP_ROW_19
    _RF_TEMP_REG_MAP_APPLY_ROW(19);
#endif
#ifdef TEMP_REG_MAP_ROW_20
    _RF_TEMP_REG_MAP_APPLY_ROW(20);
#endif
}

/* BT counterpart of rf_temp_reg_map_apply_overrides(): apply
 * CFG_TEMP_REG_BT_MAP_ROW_<idx> = c0,c1 single-row overrides to temp_reg_bt_map.
 * Same golden-fallback role, called from nv_fixzone_apply_temp_reg_map() when
 * NV has no BT table. RF_BOARD_VER==2 never reaches here: nv_fixzone_apply_temp_reg_map()
 * is guarded by #if, so this function is not called on that board. */
#if defined(TEMP_REG_BT_MAP_ROW_0)  \
 || defined(TEMP_REG_BT_MAP_ROW_1)  \
 || defined(TEMP_REG_BT_MAP_ROW_2)  \
 || defined(TEMP_REG_BT_MAP_ROW_3)  \
 || defined(TEMP_REG_BT_MAP_ROW_4)  \
 || defined(TEMP_REG_BT_MAP_ROW_5)  \
 || defined(TEMP_REG_BT_MAP_ROW_6)  \
 || defined(TEMP_REG_BT_MAP_ROW_7)  \
 || defined(TEMP_REG_BT_MAP_ROW_8)  \
 || defined(TEMP_REG_BT_MAP_ROW_9)  \
 || defined(TEMP_REG_BT_MAP_ROW_10) \
 || defined(TEMP_REG_BT_MAP_ROW_11) \
 || defined(TEMP_REG_BT_MAP_ROW_12) \
 || defined(TEMP_REG_BT_MAP_ROW_13) \
 || defined(TEMP_REG_BT_MAP_ROW_14) \
 || defined(TEMP_REG_BT_MAP_ROW_15) \
 || defined(TEMP_REG_BT_MAP_ROW_16) \
 || defined(TEMP_REG_BT_MAP_ROW_17) \
 || defined(TEMP_REG_BT_MAP_ROW_18) \
 || defined(TEMP_REG_BT_MAP_ROW_19) \
 || defined(TEMP_REG_BT_MAP_ROW_20)
#define _RF_TEMP_REG_BT_MAP_APPLY_ROW(N) \
    do { if (rf_temp_reg_bt_map_set_row((uint8_t)(N), \
            (int8_t)((const int8_t[]){TEMP_REG_BT_MAP_ROW_##N})[0], \
            (int8_t)((const int8_t[]){TEMP_REG_BT_MAP_ROW_##N})[1]) != 0) { \
            RF_LOGW("temp_reg_bt_map row %d override out of range, skipped\n", (N)); \
        } } while (0)
#else
#define _RF_TEMP_REG_BT_MAP_APPLY_ROW(N)  ((void)0)
#endif

void rf_temp_reg_bt_map_apply_overrides(void)
{
#ifdef TEMP_REG_BT_MAP_ROW_0
    _RF_TEMP_REG_BT_MAP_APPLY_ROW(0);
#endif
#ifdef TEMP_REG_BT_MAP_ROW_1
    _RF_TEMP_REG_BT_MAP_APPLY_ROW(1);
#endif
#ifdef TEMP_REG_BT_MAP_ROW_2
    _RF_TEMP_REG_BT_MAP_APPLY_ROW(2);
#endif
#ifdef TEMP_REG_BT_MAP_ROW_3
    _RF_TEMP_REG_BT_MAP_APPLY_ROW(3);
#endif
#ifdef TEMP_REG_BT_MAP_ROW_4
    _RF_TEMP_REG_BT_MAP_APPLY_ROW(4);
#endif
#ifdef TEMP_REG_BT_MAP_ROW_5
    _RF_TEMP_REG_BT_MAP_APPLY_ROW(5);
#endif
#ifdef TEMP_REG_BT_MAP_ROW_6
    _RF_TEMP_REG_BT_MAP_APPLY_ROW(6);
#endif
#ifdef TEMP_REG_BT_MAP_ROW_7
    _RF_TEMP_REG_BT_MAP_APPLY_ROW(7);
#endif
#ifdef TEMP_REG_BT_MAP_ROW_8
    _RF_TEMP_REG_BT_MAP_APPLY_ROW(8);
#endif
#ifdef TEMP_REG_BT_MAP_ROW_9
    _RF_TEMP_REG_BT_MAP_APPLY_ROW(9);
#endif
#ifdef TEMP_REG_BT_MAP_ROW_10
    _RF_TEMP_REG_BT_MAP_APPLY_ROW(10);
#endif
#ifdef TEMP_REG_BT_MAP_ROW_11
    _RF_TEMP_REG_BT_MAP_APPLY_ROW(11);
#endif
#ifdef TEMP_REG_BT_MAP_ROW_12
    _RF_TEMP_REG_BT_MAP_APPLY_ROW(12);
#endif
#ifdef TEMP_REG_BT_MAP_ROW_13
    _RF_TEMP_REG_BT_MAP_APPLY_ROW(13);
#endif
#ifdef TEMP_REG_BT_MAP_ROW_14
    _RF_TEMP_REG_BT_MAP_APPLY_ROW(14);
#endif
#ifdef TEMP_REG_BT_MAP_ROW_15
    _RF_TEMP_REG_BT_MAP_APPLY_ROW(15);
#endif
#ifdef TEMP_REG_BT_MAP_ROW_16
    _RF_TEMP_REG_BT_MAP_APPLY_ROW(16);
#endif
#ifdef TEMP_REG_BT_MAP_ROW_17
    _RF_TEMP_REG_BT_MAP_APPLY_ROW(17);
#endif
#ifdef TEMP_REG_BT_MAP_ROW_18
    _RF_TEMP_REG_BT_MAP_APPLY_ROW(18);
#endif
#ifdef TEMP_REG_BT_MAP_ROW_19
    _RF_TEMP_REG_BT_MAP_APPLY_ROW(19);
#endif
#ifdef TEMP_REG_BT_MAP_ROW_20
    _RF_TEMP_REG_BT_MAP_APPLY_ROW(20);
#endif
}

// Calculate bias register values based on temperature and reference
void calculate_bias_values(int temp, int ref, int *hd, int *ho, int *ld, int *lo) {
    if (temp == TEMP_NORMAL) {
        *lo = ref;
        *ho = 7;
        *ld = FIXED_POINT_ROUND(1.3 * ref);  // 1.3 * ref, fixed-point rounding
        *hd = *ho + 2;
    } else if (temp == TEMP_LOW) {
        *lo = FIXED_POINT_ROUND(1.3 * ref);  // 1.3 * ref, fixed-point rounding
        *ho = 9;
        *ld = FIXED_POINT_ROUND(1.2 * (*lo));  // 1.2 * lo, fixed-point rounding
        *hd = *ho + 2;
    } else if (temp == TEMP_HIGH) {
        *lo = FIXED_POINT_ROUND(0.9 * ref);  // 0.9 * ref, fixed-point rounding
        *ho = 7;
        *ld = *lo;
        *hd = *ho;
    }
}

// Linear interpolation function
int linear_interpolate(int temp, int temp1, int temp2, int value1, int value2) {
    return value1 + (value2 - value1) * (temp - temp1) / (temp2 - temp1);
}

// Main function to calculate interpolated register values based on temperature
void calculate_interpolated_values(int32_t temp, int32_t ref, int32_t *hd, int32_t *ho, int32_t *ld, int32_t *lo) {
    int hd_n, ho_n, ld_n, lo_n;
    int hd_h, ho_h, ld_h, lo_h;
    int hd_l, ho_l, ld_l, lo_l;

    // Calculate base values for 25°C, -40°C, and 85°C
    calculate_bias_values(TEMP_NORMAL, ref, &hd_n, &ho_n, &ld_n, &lo_n);
    calculate_bias_values(TEMP_LOW, ref, &hd_l, &ho_l, &ld_l, &lo_l);
    calculate_bias_values(TEMP_HIGH, ref, &hd_h, &ho_h, &ld_h, &lo_h);

    RF_LOGV("25' - hd:%d, ho:%d, ld:%d, lo:%d\n", hd_n, ho_n, ld_n, lo_n);
    RF_LOGV("-40' - hd:%d, ho:%d, ld:%d, lo:%d\n", hd_l, ho_l, ld_l, lo_l);
    RF_LOGV("85' - hd:%d, ho:%d, ld:%d, lo:%d\n", hd_h, ho_h, ld_h, lo_h);

    // Perform linear interpolation
    if (temp >= TEMP_NORMAL) {
        temp = (temp > TEMP_HIGH) ? TEMP_HIGH : temp;
        *lo = linear_interpolate(temp, TEMP_NORMAL, TEMP_HIGH, lo_n, lo_h);
        *ho = linear_interpolate(temp, TEMP_NORMAL, TEMP_HIGH, ho_n, ho_h);
        *ld = linear_interpolate(temp, TEMP_NORMAL, TEMP_HIGH, ld_n, ld_h);
        *hd = linear_interpolate(temp, TEMP_NORMAL, TEMP_HIGH, hd_n, hd_h);
    } else if (temp < TEMP_NORMAL) {
        temp = (temp < TEMP_LOW) ? TEMP_LOW : temp;
        *lo = linear_interpolate(temp, TEMP_LOW, TEMP_NORMAL, lo_l, lo_n);
        *ho = linear_interpolate(temp, TEMP_LOW, TEMP_NORMAL, ho_l, ho_n);
        *ld = linear_interpolate(temp, TEMP_LOW, TEMP_NORMAL, ld_l, ld_n);
        *hd = linear_interpolate(temp, TEMP_LOW, TEMP_NORMAL, hd_l, hd_n);
    }

    *lo = (*lo < 0) ? 0 : (*lo > 15 ? 15 : *lo);
    *ho = (*ho < 0) ? 0 : (*ho > 15 ? 15 : *ho);
    *ld = (*ld < 0) ? 0 : (*ld > 15 ? 15 : *ld);
    *hd = (*hd < 0) ? 0 : (*hd > 15 ? 15 : *hd);
}

#if RF_BOARD_VER == 2 //Taoyun
bool rf_por_temp_config(int32_t temp, uint32_t ref)
{
    bool ret = false;
#if 1
    RF_LOGV("Current die temperature :%d, ref = %d\n", temp, ref);
    int32_t hd, ho, ld, lo;
    int32_t last_ld, last_hd;
    IP_RFIF->REG_TX_DAC_LOGIC0.bit.REG_RFDAC_SRC_10U_TRIM_DSSS = temp_reg_map[temp2idx(temp)][0];
    IP_RFIF->REG_TX_DAC_LOGIC0.bit.REG_RFDAC_SRC_10U_TRIM_OFDM = temp_reg_map[temp2idx(temp)][0];
    IP_RFIF->REG_TX_REG1.bit.RF_TX_PPA_IN_ATT_RES = temp_reg_map[temp2idx(temp)][1];

    if (!ref) {
        //RF_LOGW("BIAS REF not programmed in efuse :%d\n", ref);
        ref = DEF_BIASL_WF;
    }

    calculate_interpolated_values(temp, ref, &hd, &ho, &ld, &lo);

    RF_LOGV("HD:%d, HO:%d, LD:%d, LO:%d\n", hd, ho, ld, lo);
    last_ld = IP_RFIF->REG_TX_LOGIC9.bit.REG_RF_TX_PA_BIASL_WF_DSSS;
    last_hd = IP_RFIF->REG_TX_LOGIC9.bit.REG_RF_TX_PA_BIASH_WF_DSSS;
    if (last_ld != ld || last_hd != hd) {
        ret = true;
        IP_RFIF->REG_TX_LOGIC9.bit.REG_RF_TX_PA_BIASL_WF_DSSS = ld;
        IP_RFIF->REG_TX_LOGIC9.bit.REG_RF_TX_PA_BIASL_WF_OFDM = ld;
        IP_RFIF->REG_TX_LOGIC9.bit.REG_RF_TX_PA_BIASH_WF_DSSS = hd;
        IP_RFIF->REG_TX_LOGIC9.bit.REG_RF_TX_PA_BIASH_WF_OFDM = hd;
    }
    IP_RFIF->REG_TX_REG1.bit.RF_TX_PA_BIASL_BT = lo;
    IP_RFIF->REG_TX_REG1.bit.RF_TX_PA_BIASH_BT = ho;
    if(temp < TEMP_LDO_THRESH) {
        IP_RFIF->REG_SX_REG0.bit.RF_SX_LDO_OUT = 5;
    } else {
        IP_RFIF->REG_SX_REG0.bit.RF_SX_LDO_OUT = 4;
    }
#endif
    return ret;
}
#else
/* Reserve API here for temp PoR configuration */
bool rf_por_temp_config(int32_t temp)
{
    bool ret = false;
    int8_t power_offset = 0;
    int8_t tbl_idx = temp2idx(temp);
    /* Record the temperature compensation applied last time so that the ATE/MFG
     * path can undo it before re-applying, avoiding accumulation across calls
     * (the register holds the user-programmed base value + last comp). */
    static int8_t last_temp_comp = 0;

    if (temp >= TEMP_NORMAL + 10) {
        IP_RFIF->REG_TX_DAC_LOGIC0.bit.REG_RFDAC_SRC_10U_TRIM_DSSS = temp_reg_map[tbl_idx][0];
        IP_RFIF->REG_TX_DAC_LOGIC0.bit.REG_RFDAC_SRC_10U_TRIM_OFDM = temp_reg_map[tbl_idx][0];
    } else {
        IP_RFIF->REG_TX_DAC_LOGIC0.bit.REG_RFDAC_SRC_10U_TRIM_DSSS = temp_reg_map[temp2idx(TEMP_NORMAL)][0];
        IP_RFIF->REG_TX_DAC_LOGIC0.bit.REG_RFDAC_SRC_10U_TRIM_OFDM = temp_reg_map[temp2idx(TEMP_NORMAL)][0];
    }

    if (wf_power_offset_en)
        power_offset = wf_power_offset_reg[RFIF->REG_CTRL0.bit.WF_CHANNEL];
    #if defined(WIFI_RAM_ATE) || defined(MFG_RAM_TEST) || defined(MFG_RF_TEST)
    else {
        /* ATE/MFG: the register holds (user base + last temp comp). Undo the
         * last comp to recover the user-programmed base before re-applying,
         * so repeated calls do not accumulate. */
        power_offset = (int8_t)SIGN(IP_NEW_DFE->REG_TPC_CTRL_COMMON.bit.CFG_TPC_PWR_OFFSET, 6);
        power_offset += last_temp_comp;
    }
    #endif

    power_offset -= temp_reg_map[tbl_idx][1];
    #if defined(WCN_TYPE_BT)
    /* BT TX power temperature compensation */
    IP_RFIF->REG_TX_REG3.bit.RF_TX_ABB_TIA_RFB_BT = temp_reg_bt_map[tbl_idx][0];
    IP_RFIF->REG_TX_REG0.bit.RF_TX_PPA_BIASL_BT   = temp_reg_bt_map[tbl_idx][1];
    #endif
    IP_NEW_DFE->REG_TPC_CTRL_COMMON.bit.CFG_TPC_PWR_OFFSET = power_offset;
    /*power offset changed, dpd remap should be applied again*/
    if (rf_cali.ops && rf_cali.ops->txdpd_remap_pred)
        rf_cali.ops->txdpd_remap_pred();

    #if defined(WIFI_RAM_ATE) || defined(MFG_RAM_TEST) || defined(MFG_RF_TEST)
    /* Record the temp comp actually applied this call, so the next ATE/MFG
     * call can undo it. Matches the subtraction above. */
    last_temp_comp = temp_reg_map[tbl_idx][1];
    #endif
    if (temp < TEMP_LDO_THRESH) {
        IP_RFIF->REG_SX_REG0.bit.RF_SX_LDO_OUT = 5;
    } else {
        IP_RFIF->REG_SX_REG0.bit.RF_SX_LDO_OUT = 4;
    }
    #if RF_BOARD_VER == 6 //MIDEA module
    RF_LOGW("Die temp:%d, idx:%d, power_offset:%d, dac_trim:%d\n",\
        temp,\
        tbl_idx,\
        power_offset,\
        IP_RFIF->REG_TX_DAC_LOGIC0.bit.REG_RFDAC_SRC_10U_TRIM_DSSS
        );
    #else
   /* RF_LOGI("Die temp:%d, idx:%d, power_offset:%d, dac_trim:%d\n",\
        temp,\
        tbl_idx,\
        IP_NEW_DFE->REG_TPC_CTRL_COMMON.bit.CFG_TPC_PWR_OFFSET,\
        IP_RFIF->REG_TX_DAC_LOGIC0.bit.REG_RFDAC_SRC_10U_TRIM_DSSS
        );*/
    #endif
    return ret;
}

void rf_pa_bias_config(uint32_t ref, int32_t temp)
{
    int32_t hd, ho, ld, lo;

    if (!ref) {
        RF_LOGW("PA BIAS REF not programmed in efuse :%d\n", ref);
        ref = DEF_BIASL_WF;
    }
    RF_LOGV("Die temp:%d, PA bias ref:%d\n", temp, ref);
    calculate_interpolated_values(temp, ref, &hd, &ho, &ld, &lo);
    RF_LOGV("HD:%d, HO:%d, LD:%d, LO:%d\n", hd, ho, ld, lo);
    IP_RFIF->REG_TX_LOGIC9.bit.REG_RF_TX_PA_BIASL_WF_DSSS = ld;
    IP_RFIF->REG_TX_LOGIC9.bit.REG_RF_TX_PA_BIASL_WF_OFDM = ld;
    IP_RFIF->REG_TX_LOGIC9.bit.REG_RF_TX_PA_BIASH_WF_DSSS = hd;
    IP_RFIF->REG_TX_LOGIC9.bit.REG_RF_TX_PA_BIASH_WF_OFDM = hd;
    IP_RFIF->REG_TX_REG1.bit.RF_TX_PA_BIASL_BT = lo;
    IP_RFIF->REG_TX_REG1.bit.RF_TX_PA_BIASH_BT = ho;
        return;
}
#endif

#define BT_CRM_CLKGATEPHYFCTRL0_ADDR   0x4B400010
#define BT_MACBYP_CLKEN_ADDR           0x4B90000C

/// Macro to read a platform register
#define REG_PL_RD(addr)              (*(volatile uint32_t *)(addr))

/// Macro to write a platform register
#define REG_PL_WR(addr, value)       (*(volatile uint32_t *)(addr)) = (value)


void wf_macbyp_clken_set(uint32_t value)
{
    REG_PL_WR(BT_MACBYP_CLKEN_ADDR, value);
}

void wf_crm_rcclkforce_setf(uint8_t rcclkforce)
{
    //ASSERT_ERR((((uint32_t)rcclkforce << 27) & ~((uint32_t)0x08000000)) == 0);
    REG_PL_WR(BT_CRM_CLKGATEPHYFCTRL0_ADDR, (REG_PL_RD(BT_CRM_CLKGATEPHYFCTRL0_ADDR) & ~((uint32_t)0x08000000)) | ((uint32_t)rcclkforce << 27));
}

void rf_init()
{
    RF_LOGD("==== rf_init start ==========\n");
    CALI_MEM_START_ADDR = (uint32_t)MEM_DUMP_START_ADDR;
    CALI_MEM_MID_ADDR = (uint32_t)MEM_DUMP_MID_ADDR;
    CALI_MEM_END_ADDR = (uint32_t)MEM_DUMP_END_ADDR;
    CALI_MEM_START_OFFSET = ((uint32_t)MEM_DUMP_START_ADDR & ~0x20000000);
    CALI_MEM_MID_OFFSET = ((uint32_t)MEM_DUMP_MID_ADDR & ~0x20000000);
    CALI_MEM_END_OFFSET = ((uint32_t)MEM_DUMP_END_ADDR & ~0x20000000);

    rf_entry.params.version = rf_get_version();
    rf_por_config();
#if !defined(RF_PPA_GAIN_SCALE_BY_POWER_OFFSET)
    rf_update_ppa_gain();
#endif
    rf_load_mfg_cali_goldden();
    rf_load_nv_config();
    rf_delay_config(CRM_GetCmn_peri_pclkFreq());
    rf_war_config();
    #if defined(WCN_TYPE_WF) || RFCALI_WF_EN == 1
    //get para from efuse
    ls_get_efuse_para();
    #endif
    wf_clk_init();
    wf_soc_init();

#if defined(WCN_TYPE_WF)
    /* update efuse calibrate data; also applies NV/Makefile temp_reg_map
     * overrides (flash > golden) before the first POR below. */
    nv_fixzone_load_rf_config();
#endif
    #if defined(WCN_TYPE_WF) || RFCALI_WF_EN == 1
    /* First POR runs after nv_fixzone_load_rf_config so the temperature
     * compensation table already reflects NV (flash) > Makefile (golden)
     * > compiled default priority; no replay needed. (temp_reg_map has no
     * efuse source: the table is hardcoded in rf_drv.c.) */
    ls_temp_default_por(); //default 26 temp por
    #endif
#if defined(WCN_TYPE_BT)
    bt_clk_init();
#endif
}

void rf_init_bt()
{
    RF_LOGD("==== rf_init bt ==========\n");

    rf_entry.params.version = rf_get_version();
    rf_por_config();

    rf_delay_config(CRM_GetCmn_peri_pclkFreq());

#if defined(WCN_TYPE_BT)
    bt_clk_init();
#endif
}

_PM_TEXT_TEXT void rf_set_channel_sx(uint16_t freq)
{
    uint16_t intg = freq / 18;
    uint32_t frac = (freq % 18 << 20) / 18;

    /* Set LO freq */
    RFIF->REG_SX_REG1.bit.RF_SX_SDM_VDDRES = 0;
    RFIF->REG_SX_LOGIC0.bit.REG_RF_SX_DIVN_INTEG = intg;
    RFIF->REG_SX_LOGIC0.bit.RF_SX_DIVN_INTEG_FORCE = 1;
    RFIF->REG_SX_LOGIC1.bit.REG_RF_SX_DIVN_FRAC = frac;
    RFIF->REG_SX_LOGIC1.bit.RF_SX_DIVN_FRAC_FORCE = 1;
    RFIF->REG_SX_LOGIC1.bit.RF_SX_DIG_START_FORCE = 1;
    RFIF->REG_SX_LOGIC1.bit.REG_RF_SX_DIG_START = 0;
    rf_udelay(10);
    RFIF->REG_SX_LOGIC1.bit.REG_RF_SX_DIG_START = 1;
    //RF_LOGD("rf_set_channel_sx=%d intg=%d frac=%d\n", freq, intg, frac);
}

_PM_TEXT_TEXT void rf_set_channel(uint16_t freq)
{
    P_RF_CALI_OPS cali = rf_cali.ops;

    rf_set_channel_sx(freq);
    RFIF->REG_SX_LOGIC0.bit.RF_SX_DIVN_INTEG_FORCE = 0;
    RFIF->REG_SX_LOGIC1.bit.RF_SX_DIVN_FRAC_FORCE = 0;
    RFIF->REG_SX_LOGIC1.bit.RF_SX_DIG_START_FORCE = 0;

#if defined(WCN_TYPE_WF) || RFCALI_WF_EN == 1
#if CONFIG_PM
    bool dpd_remap = !rf_pm_suspended;
#else
    bool dpd_remap = true;
#endif

    /* Set wf_channel level for PA balun cap */
    /* PA_CAP_SW_0 [2412M, 2435M]
     * PA_CAP_SW_1 [2436M, 2459M]
     * PA_CAP_SW_2 [2460M, 2484M]
     * */
#define FREQ_LOW  2430
#define FREQ_HIGH 2455
    if (freq > FREQ_HIGH) {
        RFIF->REG_CTRL0.bit.WF_CHANNEL = 2;
        if (wf_power_offset_en)
            IP_NEW_DFE->REG_TPC_CTRL_COMMON.bit.CFG_TPC_PWR_OFFSET = wf_power_offset_reg[2];
        if (dpd_remap)
            cali->txdpd_remap_pred();
    #ifdef RF_SELF_CALI_FROM_NV
        if (dpd_remap && nv_tx_pred_table_chan_hig[0][0].re != 0) {
            ls_dpd_mark_nv(true);
            for (int i = 0; i < DPD_COMP_TABLE_CNT; i++)
                cali->txdpd_result(dpd_cfg_table[i].pred_lut_idx, (void *)&nv_tx_pred_table_chan_hig[i][0]);
            for (int i = 0; i < DPD_REST_TABLE_CNT; i++) {
                int8_t rest_pred_lut_idx = (int8_t)dpd_cfg_table[0].pred_lut_idx - i - 1;
                if (rest_pred_lut_idx < 0)
                    break;
                cali->txdpd_result(rest_pred_lut_idx, (void *)&nv_tx_pred_rest_table_chan_hig[i][0]);
            }
        }
    #endif
    }
    else if (freq > FREQ_LOW) {
        RFIF->REG_CTRL0.bit.WF_CHANNEL = 1;
        if (wf_power_offset_en)
            IP_NEW_DFE->REG_TPC_CTRL_COMMON.bit.CFG_TPC_PWR_OFFSET = wf_power_offset_reg[1];
        if (dpd_remap)
            cali->txdpd_remap_pred();
    #ifdef RF_SELF_CALI_FROM_NV
        if (dpd_remap && nv_tx_pred_table_chan_mid[0][0].re != 0) {
            ls_dpd_mark_nv(true);
            for (int i = 0; i < DPD_COMP_TABLE_CNT; i++)
                cali->txdpd_result(dpd_cfg_table[i].pred_lut_idx, (void *)&nv_tx_pred_table_chan_mid[i][0]);
            for (int i = 0; i < DPD_REST_TABLE_CNT; i++) {
                int8_t rest_pred_lut_idx = (int8_t)dpd_cfg_table[0].pred_lut_idx - i - 1;
                if (rest_pred_lut_idx < 0)
                    break;
                cali->txdpd_result(rest_pred_lut_idx, (void *)&nv_tx_pred_rest_table_chan_mid[i][0]);
            }
        }
    #endif
    }
    else {
        RFIF->REG_CTRL0.bit.WF_CHANNEL = 0;
        if (wf_power_offset_en)
            IP_NEW_DFE->REG_TPC_CTRL_COMMON.bit.CFG_TPC_PWR_OFFSET = wf_power_offset_reg[0];
        if (dpd_remap)
            cali->txdpd_remap_pred();
    #ifdef RF_SELF_CALI_FROM_NV
        if (dpd_remap && nv_tx_pred_table_chan_low[0][0].re != 0) {
            ls_dpd_mark_nv(true);
            for (int i = 0; i < DPD_COMP_TABLE_CNT; i++)
                cali->txdpd_result(dpd_cfg_table[i].pred_lut_idx, (void *)&nv_tx_pred_table_chan_low[i][0]);
            for (int i = 0; i < DPD_REST_TABLE_CNT; i++) {
                int8_t rest_pred_lut_idx = (int8_t)dpd_cfg_table[0].pred_lut_idx - i - 1;
                if (rest_pred_lut_idx < 0)
                    break;
                cali->txdpd_result(rest_pred_lut_idx, (void *)&nv_tx_pred_rest_table_chan_low[i][0]);
            }
        }
    #endif
    }
#if defined(RF_PPA_GAIN_SCALE_BY_POWER_OFFSET)
    rf_scale_ppa_gain();
#endif
#endif
}

void bt_rf_set_channel(uint16_t freq)
{
    rf_set_channel_sx(freq);
}

void rf_set_tx_power(uint8_t power)
{
    RFIF->REG_TX_LOGIC3.bit.REG_RF_TX_PPA_GAIN_BT_7 = power;
}

void rf_start_test_tone(uint16_t channel, uint8_t power)
{
    // BT_WF force free, auto end, wifi end
    RFIF->REG_CTRL0.bit.BT_WF_FORCE = 0;
    RFIF->REG_CTRL0.bit.REG_BT_WF = 0;

    RFIF->REG_CTRL0.bit.AUTO_END = 1;
    RFIF->REG_CTRL0.bit.WF_END = 1;

    rf_udelay(100);

    // enable bbpll
    IP_SYSNODEF->REG_BBPLL_CFG0.bit.BBPLL_ENABLE = 1;

    // start auto mode, wifi start
    RFIF->REG_CTRL0.bit.AUTO_EN = 1;
    RFIF->REG_CTRL0.bit.AUTO_MODE = 1;
    RFIF->REG_CTRL0.bit.WF_START = 1;
    RFIF->REG_CTRL0.bit.AUTO_START = 1;

    // set power
    RFIF->REG_TX_LOGIC4.bit.RF_TX_PPA_GAIN_WF_FORCE = 1;
    RFIF->REG_TX_LOGIC4.bit.REG_RF_TX_PPA_GAIN_WF_0 = power;

    RFIF->REG_TX_LOGIC9.bit.RF_TX_PA_EN_FORCE = 1;
    //RFIF->REG_TX_LOGIC9.bit.REG_RF_TX_PA_EN = 1

    RFIF->REG_TX_LOGIC12.bit.RF_TX_ABB_TIA_RFB_WF_FORCE = 1;
    RFIF->REG_TX_LOGIC12.bit.REG_RF_TX_ABB_TIA_RFB_WF_0 = 5;

    RFIF->REG_TX_LOGIC10.bit.RF_TX_PA_CAP_SW_WF_FORCE = 1;
    RFIF->REG_TX_LOGIC10.bit.REG_RF_TX_PA_CAP_SW_WF_0_OFDM = 20;

    RFIF->REG_TX_LOGIC0.bit.RF_TX_PPA_CAP_SW_WF_FORCE = 1;
    RFIF->REG_TX_LOGIC0.bit.REG_RF_TX_PPA_CAP_SW_WF_0_DSSS = 10;

    // set channel
    bt_rf_set_channel(channel);

    // force dac value
    RFIF->REG_TX_DAC_LOGIC0.bit.RFDAC_DACIN_I_FORCE = 1;
    RFIF->REG_TX_DAC_LOGIC0.bit.REG_RFDAC_DACIN_I = 0;

    RFIF->REG_TX_DAC_LOGIC1.bit.RFDAC_DACIN_Q_FORCE = 1;
    RFIF->REG_TX_DAC_LOGIC1.bit.REG_RFDAC_DACIN_Q = 2048;
}

void rf_stop_test_tone(void)
{
    //  auto end, wifi end
    RFIF->REG_CTRL0.bit.AUTO_END = 1;
    RFIF->REG_CTRL0.bit.WF_END = 1;
    // disable auto_en, auto_mode
    RFIF->REG_CTRL0.bit.AUTO_EN = 0;
    RFIF->REG_CTRL0.bit.AUTO_MODE = 0;

    // free power force
    RFIF->REG_TX_LOGIC4.bit.RF_TX_PPA_GAIN_WF_FORCE = 0;

    RFIF->REG_TX_LOGIC9.bit.RF_TX_PA_EN_FORCE = 0;

    RFIF->REG_TX_LOGIC12.bit.RF_TX_ABB_TIA_RFB_WF_FORCE = 0;
    RFIF->REG_TX_LOGIC10.bit.RF_TX_PA_CAP_SW_WF_FORCE = 0;
    RFIF->REG_TX_LOGIC0.bit.RF_TX_PPA_CAP_SW_WF_FORCE = 0;

    // free channel
    RFIF->REG_SX_LOGIC0.bit.RF_SX_DIVN_INTEG_FORCE = 0;
    RFIF->REG_SX_LOGIC1.bit.RF_SX_DIVN_FRAC_FORCE = 0;
    RFIF->REG_SX_LOGIC1.bit.RF_SX_DIG_START_FORCE = 0;

    // dac value free
    RFIF->REG_TX_DAC_LOGIC0.bit.RFDAC_DACIN_I_FORCE = 0;
    RFIF->REG_TX_DAC_LOGIC0.bit.REG_RFDAC_DACIN_I = 0;
    RFIF->REG_TX_DAC_LOGIC1.bit.RFDAC_DACIN_Q_FORCE = 0;
    RFIF->REG_TX_DAC_LOGIC1.bit.REG_RFDAC_DACIN_Q = 0;
}

void rf_sw_reset(void)
{
    RFIF->REG_CTRL0.bit.WF_END = 1;
    rf_udelay(10);
    RFIF->REG_CTRL0.bit.WF_START = 1;
    rf_udelay(10);
    //RF_LOGD("rf_sw_reset done\n");
}

static int32_t rf_suspend(int32_t rf_mode)
{
    RFIF->REG_CTRL0.bit.WF_END = 1;

    return 0;
}

static int32_t rf_resume(int32_t rf_mode)
{
    RFIF->REG_CTRL0.bit.WF_START = 1;

    return 1;
}

static void rf_update_cal_addr(uint32_t start, uint32_t end)
{
    if (end < start + MEM_DUMP_LEN)
    {
         RF_LOGE("Not enough mem buffer , not update cali addr\n");
         return;
    }

    CALI_MEM_START_ADDR = (uint32_t)start;
    CALI_MEM_MID_ADDR = (uint32_t)start + 0x2000;
    CALI_MEM_END_ADDR = (uint32_t)start + 0x4000;
    CALI_MEM_START_OFFSET = ((uint32_t)CALI_MEM_START_ADDR & ~0x20000000);
    CALI_MEM_MID_OFFSET = ((uint32_t)CALI_MEM_MID_ADDR & ~0x20000000);
    CALI_MEM_END_OFFSET = ((uint32_t)CALI_MEM_END_ADDR & ~0x20000000);

//    RF_LOGI("start addr %x, mid addr %x end addr %x start offset %x mid offset %x end offset %x \n",CALI_MEM_START_ADDR,CALI_MEM_MID_ADDR,CALI_MEM_END_ADDR,CALI_MEM_START_OFFSET,CALI_MEM_MID_OFFSET,CALI_MEM_END_OFFSET);
}

RF_OPS rf_ops = {
    .init = rf_init,
    .set_channel = rf_set_channel,
    .sw_reset = rf_sw_reset,
    .get_version = rf_get_version,
    .set_wf_ppa_gain = rf_set_wf_ppa_gain,
    .get_wf_ppa_gain = rf_get_wf_ppa_gain,
    .set_bt_ppa_gain = rf_set_bt_ppa_gain,
    .get_bt_ppa_gain = rf_get_bt_ppa_gain,
    .set_wf_abb_gain = rf_set_wf_abb_gain,
    .get_wf_abb_gain = rf_get_wf_abb_gain,
    .set_wf_dig_gain = rf_set_wf_dig_gain,
    .get_wf_dig_gain = rf_get_wf_dig_gain,
    .suspend = rf_suspend,
    .resume  = rf_resume,
    .update_cal_addr = rf_update_cal_addr,
    #if defined(WCN_TYPE_WF)
    .calc_temp = ls_calc_temp,
    .temp_rf_por_config = ls_temp_rf_por_config,
    .get_wf_factory_partition_addr = nv_get_wf_mfg_conf_base_addr,
    .dpd_cali_from_nv = ls_dpd_cali_from_nv,
    #endif
};

RF_ENTRY rf_entry = {
    .params = {
        .version = 0,
        .init_done = 0,
    },
    .ops = &rf_ops,
};

void ls_rf_probe(void)
{
    if (!rf_entry.params.init_done) {
        rf_entry.ops->init();
        rf_entry.params.init_done = 1;
    }
}

void ls_rf_sw_reset(void)
{
    rf_entry.ops->sw_reset();
}

void ls_rf_set_channel(uint16_t freq)
{
    rf_entry.ops->set_channel(freq);
}

uint8_t ls_rf_get_version(void)
{
    return (rf_entry.ops->get_version());
}

void ls_rf_set_wf_ppa_gain(uint8_t index, uint8_t ppa_val)
{
    rf_entry.ops->set_wf_ppa_gain(index, ppa_val);
}

uint8_t ls_rf_get_wf_ppa_gain(uint8_t index)
{
    return (rf_entry.ops->get_wf_ppa_gain(index));
}

void ls_rf_set_wf_abb_gain(uint8_t index, uint8_t abb_val)
{
    rf_entry.ops->set_wf_abb_gain(index, abb_val);
}

uint8_t ls_rf_get_wf_abb_gain(uint8_t index)
{
    return (rf_entry.ops->get_wf_abb_gain(index));
}

void ls_rf_set_wf_dig_gain(uint8_t index, uint16_t dig_val)
{
    rf_entry.ops->set_wf_dig_gain(index, dig_val);
}

uint16_t ls_rf_get_wf_dig_gain(uint8_t index)
{
    return (rf_entry.ops->get_wf_dig_gain(index));
}

void ls_rf_set_bt_ppa_gain(uint8_t index, uint8_t ppa_val)
{
    rf_entry.ops->set_bt_ppa_gain(index, ppa_val);
}

uint8_t ls_rf_get_bt_ppa_gain(uint8_t index)
{
    return (rf_entry.ops->get_bt_ppa_gain(index));
}

_PM_TEXT_TEXT int32_t ls_rf_suspend(int32_t rf_mode, int32_t power_off)
{
    rf_suspend(rf_mode);
#if CONFIG_PM
    if (power_off)
    {
        rf_save_regs();
        rf_pm_suspended = 1;
    }
#endif
    return 0;
}

_PM_TEXT_TEXT int32_t ls_rf_resume(int32_t rf_mode, int32_t power_off)
{
#if CONFIG_PM
    if (power_off)
    {
        rf_restore_regs();
        wf_clk_init();
    }
    rf_pm_suspended = 0;
#endif
    rf_resume(rf_mode);

    return 0;
}

void rf_if_reset(void)
{
    RFIF->REG_CTRL0.bit.SW_RST = 1;
    rf_udelay(10);
    RFIF->REG_CTRL0.bit.SW_RST = 0;
    rf_udelay(10);
    //RF_LOGD("rf_sw_reset done\n");
}
