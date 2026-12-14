/**
 ****************************************************************************************
 *
 * @file bt_drv_txpwr_adapt.c
 *
 * @brief BR/EDR local TX power adaptation (range extension), enabled by BT_TXPWR_ADAPT_EN
 *
 ****************************************************************************************
 */

#include <string.h>         // memset / memcpy
#include <stdint.h>
#include <stdbool.h>
#include "ble_drv.h"
#include "bt_drv.h"
#include "bt_glb_int.h"
#include "log_print.h"
#include "ble_plf_config.h"

#if (BT_TXPWR_ADAPT_EN)

extern uint8_t bt_power_offset_en;
extern uint8_t ld_acl_tx_power_level_get(uint8_t link_id);

/// BR/EDR power profiles
enum bt_tx_pwr_profile
{
    BT_TX_PWR_PROFILE_P0,       // near: default table
    BT_TX_PWR_PROFILE_P1,       // ~4 m: level 7 raised
    BT_TX_PWR_PROFILE_P2,       // ~6 m: levels 6-7 raised
    BT_TX_PWR_PROFILE_P3,       // ~8 m+: levels 5-7 raised
    BT_TX_PWR_PROFILE_NB,
};

/// Number of BR/EDR ACL links followed (link_id 0 .. MAX_NB_ACTIVE_ACL - 1)
#define BT_TXPWR_ADAPT_LINK_NB      (MAX_NB_ACTIVE_ACL)
/// EWMA weight 1/8: with 50-100 synced RX per second the average settles in ~100-200 ms
#define BT_TXPWR_EWMA_SHIFT         (3)
/// RSSI average kept in 1/16 dBm
#define BT_TXPWR_EWMA_SCALE         (16)
/// 28-bit BT clock (half-slots)
#define BT_TXPWR_CLK_MASK           (0x0FFFFFFF)
/// Evaluation period: 200 ms in half-slots (312.5 us)
#define BT_TXPWR_ADAPT_PERIOD_HS    (640)
/// Gap without packet after which a link restarts from P0: 2 s
#define BT_TXPWR_ADAPT_GAP_HS       (6400)
/// rssi_convert() dBm minus Ellisys dBm for the same packets. To measure on the device.
#define BT_TXPWR_RSSI_OFFSET_DB     (0)
/// Peer RSSI (dBm, Ellisys scale) at or below which P1 / P2 / P3 are entered
#define BT_TXPWR_ADAPT_P1_DBM       (-58 + BT_TXPWR_RSSI_OFFSET_DB)
#define BT_TXPWR_ADAPT_P2_DBM       (-62 + BT_TXPWR_RSSI_OFFSET_DB)
#define BT_TXPWR_ADAPT_P3_DBM       (-65 + BT_TXPWR_RSSI_OFFSET_DB)
/// Margin above the current profile threshold before stepping down (dB)
#define BT_TXPWR_ADAPT_HYST_DB      (4)
/// Consecutive evaluations above threshold + hysteresis before stepping down (15 x 200 ms = 3 s)
#define BT_TXPWR_ADAPT_DOWN_CNT     (15)

/// ACK + NAK samples of a NAK rate window; a window also closes after 1 s with fewer samples
#define BT_TXPWR_NAK_WIN_SAMPLES    (32)
#define BT_TXPWR_NAK_WIN_MAX_HS     (3200)
/// NAK rate (%) above which a window is high, high windows in a row adding one profile
#define BT_TXPWR_NAK_UP_PCT         (30)
#define BT_TXPWR_NAK_UP_WIN_NB      (2)
/// NAK rate (%) over the hold time below which one profile is removed (>= 10 dB from the cliff),
/// or fewer samples than this over the hold time (too little traffic to need the bump)
#define BT_TXPWR_NAK_DOWN_PCT       (8)
#define BT_TXPWR_NAK_DOWN_MIN_SAMPLES   (64)
/// Peer RSSI (dBm) at or below which a high NAK rate adds a profile: above, the NAK rate is
/// ~0 % at any gain and NAKs are not a power problem
#define BT_TXPWR_NAK_GATE_DBM       (-60 + BT_TXPWR_RSSI_OFFSET_DB)
/// Peer RSSI (dBm) above which the bump is cleared at once (peer close)
#define BT_TXPWR_NAK_CLEAR_DBM      (-56 + BT_TXPWR_RSSI_OFFSET_DB)
/// Hold time before removing one profile: 3 s, doubled up to 30 s when a bump comes back
/// within 2 s after a removal
#define BT_TXPWR_NAK_HOLD_MIN_HS    (9600)
#define BT_TXPWR_NAK_HOLD_MAX_HS    (96000)
#define BT_TXPWR_NAK_REUP_HS        (6400)

/// Log period: 1 s of BT clock while packets are received
#define BT_TXPWR_LOG_EN             (1)
#define BT_TXPWR_LOG_PERIOD_HS      (3200)

/// Elapsed half-slots between two BT clocks
#define BT_TXPWR_CLK_DIFF(clk_a, clk_b)   (((clk_a) - (clk_b)) & BT_TXPWR_CLK_MASK)

/// Per-link state
struct bt_txpwr_adapt_link
{
    /// Peer RSSI EWMA (1/16 dBm) and its value at the last evaluation (dBm)
    int16_t  rssi_ewma;
    int8_t   rssi_avg;
    /// 2-DH3 / 2-DH5 ACK / NAK in the current window, and since the start of the hold time
    uint16_t ack_cnt;
    uint16_t nak_cnt;
    uint16_t hold_ack_cnt;
    uint16_t hold_nak_cnt;
    /// BT clocks (half-slots): last synced packet, last evaluation, window start, hold time
    /// start, last bump removal
    uint32_t last_rx_hs;
    uint32_t last_eval_hs;
    uint32_t nak_win_hs;
    uint32_t hold_start_hs;
    uint32_t bump_down_hs;
    /// Hold time before removing one profile (half-slots)
    uint32_t bump_hold_hs;
    /// Consecutive evaluations allowing a step down / consecutive high NAK windows
    uint8_t  down_cnt;
    uint8_t  high_cnt;
    /// Base profile from the peer RSSI, profiles added for a high NAK rate, profile wanted
    uint8_t  rssi_profile;
    uint8_t  nak_bump;
    uint8_t  profile;
    /// TX power level (0..7) the controller uses for the link (LMP power control by the peer)
    uint8_t  tx_idx;
    /// At least one packet received
    bool     valid;
    /// Log counters, cleared by bt_txpwr_adapt_log()
    struct
    {
        uint16_t rx;
        uint16_t ack;
        uint16_t nak;
        int32_t  rssi_sum;
        int8_t   rssi_min;
        int8_t   rssi_max;
    } log;
};

/*
 * In RAM: read by the .ramcode TX enable ISR.
 * dBm: measured for codes 20/28/32/40, estimated for 50, code comments - 1.1 dB for the others.
 */
/// PPA gain codes of TX power levels 5, 6, 7 per profile
static uint8_t bt_tx_pwr_profile_gain[BT_TX_PWR_PROFILE_NB][3] =
{
    {11, 15, 20},   // P0: -0.1 / 2.9 / 5.9 dBm, as written by rfif_tx_power_config()
    {11, 15, 32},   // P1: -0.1 / 2.9 / 10
    {11, 20, 40},   // P2: -0.1 / 5.9 / 12
    {15, 28, 50},   // P3:  2.9 / 8   / 15
};
/// Profile wanted for BR/EDR (BT ISR) and profile loaded in the registers (TX enable ISR)
static volatile uint8_t bt_tx_pwr_profile_want;
static uint8_t bt_tx_pwr_profile_hw;

/// Profile entry thresholds, indexed by profile (P0 has none)
static const int8_t bt_txpwr_adapt_thr[BT_TX_PWR_PROFILE_NB] =
{
    127, BT_TXPWR_ADAPT_P1_DBM, BT_TXPWR_ADAPT_P2_DBM, BT_TXPWR_ADAPT_P3_DBM,
};

static struct bt_txpwr_adapt_link bt_txpwr_adapt[BT_TXPWR_ADAPT_LINK_NB];
/// BT clock of the last packet of any link, and of the last log
static uint32_t bt_txpwr_last_rx_hs;
static uint32_t bt_txpwr_log_hs;

/**
 * @brief On TX enable, load levels 5..7 of the link type about to transmit (trx_en_isr)
 *
 * @param[in] stat   TX/RX enable interrupt status
 */
__attribute__ ((section (".ramcode"))) void trx_en_tx_pwr_table_select(uint8_t stat)
{
    // Read once: the BT IRQ may run at a higher ECLIC level and change it
    uint8_t profile = bt_tx_pwr_profile_want;

    if ((stat & TXEN_ON_STAT_BIT) && !bt_power_offset_en)
    {
        if (BT_CNTL_P->REG_BT_CTRL_CHANNEL_RATE.bit.NBT_BLE)
        {
            profile = BT_TX_PWR_PROFILE_P0;
        }

        if (profile != bt_tx_pwr_profile_hw)
        {
            RFIF_P->REG_TX_LOGIC3.bit.REG_RF_TX_PPA_GAIN_BT_5 = bt_tx_pwr_profile_gain[profile][0];
            RFIF_P->REG_TX_LOGIC3.bit.REG_RF_TX_PPA_GAIN_BT_6 = bt_tx_pwr_profile_gain[profile][1];
            RFIF_P->REG_TX_LOGIC3.bit.REG_RF_TX_PPA_GAIN_BT_7 = bt_tx_pwr_profile_gain[profile][2];
            bt_tx_pwr_profile_hw = profile;
        }
    }
}

/**
 * @brief Base profile wanted from the peer RSSI: step up at once, step down one profile after
 *        BT_TXPWR_ADAPT_DOWN_CNT consecutive evaluations above threshold + hysteresis
 */
static uint8_t bt_txpwr_adapt_rssi_decide(struct bt_txpwr_adapt_link *lk, int8_t rssi)
{
    uint8_t cur    = lk->rssi_profile;
    uint8_t want   = BT_TX_PWR_PROFILE_P0;
    uint8_t target = cur;
    uint8_t p;

    for (p = BT_TX_PWR_PROFILE_P1; p < BT_TX_PWR_PROFILE_NB; p++)
    {
        if (rssi <= bt_txpwr_adapt_thr[p])
        {
            want = p;
        }
    }

    if (want > cur)
    {
        target = want;
        lk->down_cnt = 0;
    }
    else if ((cur > BT_TX_PWR_PROFILE_P0) && (rssi > (bt_txpwr_adapt_thr[cur] + BT_TXPWR_ADAPT_HYST_DB)))
    {
        lk->down_cnt++;
        if (lk->down_cnt >= BT_TXPWR_ADAPT_DOWN_CNT)
        {
            target = cur - 1;
            lk->down_cnt = 0;
        }
    }
    else
    {
        lk->down_cnt = 0;
    }

    return target;
}

/// Restart the hold time of a link
static void bt_txpwr_adapt_hold_restart(struct bt_txpwr_adapt_link *lk, uint32_t clock)
{
    lk->hold_ack_cnt  = 0;
    lk->hold_nak_cnt  = 0;
    lk->hold_start_hs = clock;
}

/**
 * @brief Update the NAK bump of a link from the NAK rate of our 2-DH3 / 2-DH5
 */
static void bt_txpwr_adapt_nak_update(struct bt_txpwr_adapt_link *lk, int8_t rssi, uint32_t clock)
{
    uint32_t samples = (uint32_t)lk->ack_cnt + lk->nak_cnt;
    uint32_t hold_samples;
    // A window closed after 1 s with too few samples is never high; its samples still count
    // in the hold time
    bool     full    = (samples >= BT_TXPWR_NAK_WIN_SAMPLES);
    bool     high    = full && ((lk->nak_cnt * 100U) > (samples * BT_TXPWR_NAK_UP_PCT));
    bool     win_end = full || (BT_TXPWR_CLK_DIFF(clock, lk->nak_win_hs) > BT_TXPWR_NAK_WIN_MAX_HS);

    if (rssi > BT_TXPWR_NAK_CLEAR_DBM)
    {
        // Peer close: NAKs there are not a power problem
        lk->nak_bump = 0;
        lk->high_cnt = 0;
        bt_txpwr_adapt_hold_restart(lk, clock);
        win_end = true;
    }
    else if (win_end)
    {
        if (high && (rssi <= BT_TXPWR_NAK_GATE_DBM))
        {
            lk->high_cnt++;
            if (lk->high_cnt >= BT_TXPWR_NAK_UP_WIN_NB)
            {
                lk->high_cnt = 0;
                if ((lk->rssi_profile + lk->nak_bump) < BT_TX_PWR_PROFILE_P3)
                {
                    lk->nak_bump++;
                    // Back soon after a removal: hold longer before the next one
                    if (BT_TXPWR_CLK_DIFF(clock, lk->bump_down_hs) <= BT_TXPWR_NAK_REUP_HS)
                    {
                        lk->bump_hold_hs <<= 1;
                        if (lk->bump_hold_hs > BT_TXPWR_NAK_HOLD_MAX_HS)
                        {
                            lk->bump_hold_hs = BT_TXPWR_NAK_HOLD_MAX_HS;
                        }
                    }
                    else
                    {
                        lk->bump_hold_hs = BT_TXPWR_NAK_HOLD_MIN_HS;
                    }
                }
            }
            bt_txpwr_adapt_hold_restart(lk, clock);
        }
        else
        {
            lk->high_cnt = 0;
            lk->hold_ack_cnt += lk->ack_cnt;
            lk->hold_nak_cnt += lk->nak_cnt;

            if (lk->nak_bump == 0)
            {
                bt_txpwr_adapt_hold_restart(lk, clock);
            }
            else if (BT_TXPWR_CLK_DIFF(clock, lk->hold_start_hs) >= lk->bump_hold_hs)
            {
                hold_samples = (uint32_t)lk->hold_ack_cnt + lk->hold_nak_cnt;
                if ((hold_samples < BT_TXPWR_NAK_DOWN_MIN_SAMPLES)
                    || ((lk->hold_nak_cnt * 100U) < (hold_samples * BT_TXPWR_NAK_DOWN_PCT)))
                {
                    lk->nak_bump--;
                    lk->bump_down_hs = clock;
                }
                bt_txpwr_adapt_hold_restart(lk, clock);
            }
        }
    }

    if (win_end)
    {
        lk->ack_cnt    = 0;
        lk->nak_cnt    = 0;
        lk->nak_win_hs = clock;
    }
}

/**
 * @brief Per-packet ACL RX report from LD (ISR context, struct ble_rf_api txpwr_rx_ind):
 *        update the link's peer RSSI average and NAK counts and, every 200 ms, its wanted
 *        profile; the highest profile of the active links is applied on the next TX enable
 *
 * @param[in] link_id   ACL link identifier
 * @param[in] sync_ok   Packet synchronized (RSSI valid)
 * @param[in] rssi      Packet RSSI (dBm)
 * @param[in] clock     BT clock of the frame (half-slots)
 * @param[in] tx_fb     Feedback on our last 2-DH3 / 2-DH5 (enum bt_txpwr_tx_fb)
 */
void bt_txpwr_adapt_rx_ind(uint8_t link_id, bool sync_ok, int8_t rssi, uint32_t clock, uint8_t tx_fb)
{
    struct bt_txpwr_adapt_link *lk;
    uint8_t profile;
    uint8_t i;

    if ((link_id < BT_TXPWR_ADAPT_LINK_NB) && sync_ok)
    {
        lk = &bt_txpwr_adapt[link_id];

        if (!lk->valid || (BT_TXPWR_CLK_DIFF(clock, lk->last_rx_hs) > BT_TXPWR_ADAPT_GAP_HS))
        {
            // First packet, or first one after a long gap (new link / reconnection)
            memset(lk, 0, sizeof(*lk));
            lk->rssi_ewma     = rssi * BT_TXPWR_EWMA_SCALE;
            lk->rssi_avg      = rssi;
            lk->last_eval_hs  = clock;
            lk->nak_win_hs    = clock;
            lk->hold_start_hs = clock;
            // No removal yet: put the last one out of the re-up window
            lk->bump_down_hs  = (clock - BT_TXPWR_NAK_REUP_HS - 1) & BT_TXPWR_CLK_MASK;
            lk->bump_hold_hs  = BT_TXPWR_NAK_HOLD_MIN_HS;
            lk->tx_idx        = ld_acl_tx_power_level_get(link_id);
            lk->valid         = true;
        }
        else
        {
            lk->rssi_ewma += ((rssi * BT_TXPWR_EWMA_SCALE) - lk->rssi_ewma) >> BT_TXPWR_EWMA_SHIFT;
        }
        lk->last_rx_hs      = clock;
        bt_txpwr_last_rx_hs = clock;

        if ((lk->log.rx == 0) || (rssi < lk->log.rssi_min))
        {
            lk->log.rssi_min = rssi;
        }
        if ((lk->log.rx == 0) || (rssi > lk->log.rssi_max))
        {
            lk->log.rssi_max = rssi;
        }
        lk->log.rx++;
        lk->log.rssi_sum += rssi;

        if (tx_fb == BT_TXPWR_TX_FB_ACK)
        {
            lk->ack_cnt++;
            lk->log.ack++;
        }
        else if (tx_fb == BT_TXPWR_TX_FB_NAK)
        {
            lk->nak_cnt++;
            lk->log.nak++;
        }

        if (BT_TXPWR_CLK_DIFF(clock, lk->last_eval_hs) >= BT_TXPWR_ADAPT_PERIOD_HS)
        {
            lk->last_eval_hs = clock;
            lk->rssi_avg     = (int8_t)(lk->rssi_ewma / BT_TXPWR_EWMA_SCALE);
            lk->rssi_profile = bt_txpwr_adapt_rssi_decide(lk, lk->rssi_avg);
            bt_txpwr_adapt_nak_update(lk, lk->rssi_avg, clock);
            lk->profile = lk->rssi_profile + lk->nak_bump;
            if (lk->profile > BT_TX_PWR_PROFILE_P3)
            {
                lk->profile = BT_TX_PWR_PROFILE_P3;
            }
            lk->tx_idx = ld_acl_tx_power_level_get(link_id);

            // Highest profile wanted by the links heard within the last BT_TXPWR_ADAPT_GAP_HS
            profile = BT_TX_PWR_PROFILE_P0;
            for (i = 0; i < BT_TXPWR_ADAPT_LINK_NB; i++)
            {
                if (bt_txpwr_adapt[i].valid
                    && (BT_TXPWR_CLK_DIFF(clock, bt_txpwr_adapt[i].last_rx_hs) <= BT_TXPWR_ADAPT_GAP_HS)
                    && (bt_txpwr_adapt[i].profile > profile))
                {
                    profile = bt_txpwr_adapt[i].profile;
                }
            }
            bt_tx_pwr_profile_want = profile;
        }
    }
}

/**
 * @brief Reset the adaptation (rfif_tx_power_config(): BT open and HCI reset). The registers
 *        have just been loaded with the default table, i.e. P0.
 */
void bt_txpwr_adapt_init(void)
{
    memset(bt_txpwr_adapt, 0, sizeof(bt_txpwr_adapt));
    bt_tx_pwr_profile_want = BT_TX_PWR_PROFILE_P0;
    bt_tx_pwr_profile_hw   = BT_TX_PWR_PROFILE_P0;
    bt_txpwr_last_rx_hs    = 0;
    bt_txpwr_log_hs        = 0;
}

#endif // BT_TXPWR_ADAPT_EN
