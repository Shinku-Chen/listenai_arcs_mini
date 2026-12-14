/**
 ****************************************************************************************
 *
 * @file bt_app_api.h
 *
 * @brief Application-facing Bluetooth API.
 *
 * Copyright (C) ListenAI 2020-2099
 *
 *
 ****************************************************************************************
 */

#ifndef BT_APP_API_H_
#define BT_APP_API_H_

/*
 * INCLUDE FILES
 ****************************************************************************************
 */
#include "bt_arch_config.h"
#include "os_task_init.h"
#include "ble_gap.h"
#include "bt_a2dp.h"
/*
 * DEFINES
 ****************************************************************************************
*/
typedef struct ble_hogpd_info
{
    /// Bt connect index.
    uint8_t              conidx;
    /// Aud frame number.
    uint8_t              report_idx;
    /// Aud packet length.
    uint16_t             len;
    /// Aud data.
    uint8_t              value[__ARRAY_EMPTY];
}ble_hogpd_info_t;

typedef struct bt_open_info
{
    ///  app type.
    uint8_t              type;
}bt_open_info_t;

typedef struct ble_adv_info
{
    ///  app adv id.
    uint8_t              adv_id;
    /// app adv type @see enum app_adv_type
    uint8_t              adv_type;
}ble_adv_info_t;

typedef struct ble_scan_info
{
    uint8_t   scan_id;

    uint8_t   scan_param_dft;

    uint8_t   scan_type;

    uint8_t   scan_phy;

    uint8_t   scan_intv;

    uint8_t   scan_win;
}ble_scan_info_t;


typedef struct ble_conn_info
{
    gap_bdaddr_t addr;

    uint8_t  phy;

    uint16_t conn_intv_min;

    uint16_t conn_intv_max;

    uint16_t conn_latency;

    uint16_t conn_super_to;
}ble_conn_info_t;



typedef struct ble_disconn_info
{
    uint8_t conidx;

    uint8_t reason;

}ble_disconn_info_t;


typedef struct ble_conn_update_info
{
    uint8_t  conhdl;

    uint16_t intv_min;
    /// Connection interval maximum
    uint16_t intv_max;
    /// Latency
    uint16_t latency;
    /// Supervision timeout
    uint16_t time_out;

}ble_conn_update_info_t;


 typedef struct bt_scan_info
 {
     uint8_t scan_en;
 }bt_scan_info_t;

  typedef struct bt_inquiry_info
 {
     uint8_t    disc_mode;
     uint8_t    max_count;
     uint8_t    inq_len;
 }bt_inquiry_info_t;

  typedef struct bt_connect_info
 {
     ///addr
     gap_bdaddr_t addr;
     ///type
     uint16_t type;
     ///clock offset
     uint16_t clk_off;
     ///page scan repeat mode
     uint8_t page_scan_rep_mode;
 }bt_connect_info_t;

typedef struct ble_net_cfg_info
{
    /// Bt connect index.
    uint8_t              conidx;
    /// opcode.
    uint8_t              op;
    /// status.
    uint16_t             status;
    /// data length.
    uint16_t             len;
    /// data.
    uint8_t              value[__ARRAY_EMPTY];
}ble_net_cfg_info_t;

/// A2DP enable info
typedef struct bt_a2dp_enable_info
{
    ///
    uint8_t  a2dp_role;
    ///
    uint8_t  aac_support;
} bt_a2dp_enable_info_t;

/// A2DP connect info
typedef struct bt_a2dp_connect_info
{
    ///
    uint8_t  conidx;
    ///
    uint8_t  role;
} bt_a2dp_connect_info_t;

/// A2DP start info
typedef struct bt_a2dp_start_info
{
    uint8_t  conidx;
} bt_a2dp_start_info_t;

typedef struct bt_a2dp_caps_info
{
    uint8_t role;
    bt_a2dp_meida_caps_cfg_t caps;
} bt_a2dp_caps_info_t;

/// A2DP send media info (local pointer)
/* Local BT-task queue payload: accepted buffer is returned on completion. */
typedef struct
{
    ///
    uint8_t  conidx;
    ///
    uint8_t  frame_num;
    ///
    uint16_t len;
    ///
    uint8_t *data;
} bt_a2dp_send_media_info_t;

/// HFP enable info
typedef struct bt_hfp_enable_info
{
    ///
    uint8_t  hfp_role;
    /// Keep all feature bits defined by enum bt_hfp_feats.
    uint32_t hfp_feats;
} bt_hfp_enable_info_t;

/// HFP connect info
typedef struct bt_hfp_connect_info
{
    ///
    uint8_t  conidx;
    ///
    uint8_t  peer_role;
} bt_hfp_connect_info_t;

/// HFP set codec type info
typedef struct bt_hfp_set_codec_info
{
    ///
    uint8_t  conidx;
    ///
    uint8_t  codec_type;
} bt_hfp_set_codec_info_t;

/// HFP call start info
typedef struct bt_hfp_call_start_info
{
    ///
    uint8_t  conidx;
    ///
    uint8_t  call_idx;
} bt_hfp_call_start_info_t;

/// HFP call add audio info
typedef struct bt_hfp_call_add_audio_info
{
    ///
    uint8_t  conidx;
    ///
    uint8_t  codec_type;
} bt_hfp_call_add_audio_info_t;

/// HFP call remove audio info
typedef struct bt_hfp_call_remove_audio_info
{
    ///
    uint8_t  conidx;
    ///
    uint8_t  reason;
} bt_hfp_call_remove_audio_info_t;

/// HFP call incomming info
typedef struct bt_hfp_call_incomming_info
{
    ///
    uint8_t  conidx;
    ///
    uint8_t  idx;
} bt_hfp_call_incomming_info_t;

typedef struct bt_hfp_call_accept_info
{
    uint8_t conidx;
    uint8_t call_idx;
    uint8_t accept;
} bt_hfp_call_accept_info_t;

typedef struct bt_hfp_value_info
{
    uint8_t conidx;
    uint8_t value;
} bt_hfp_value_info_t;

typedef struct bt_hfp_status_info
{
    uint8_t conidx;
    uint8_t status_type;
    uint16_t status_val;
} bt_hfp_status_info_t;

typedef struct bt_hfp_data_info
{
    uint8_t conidx;
    uint8_t type;
    uint16_t len;
    uint8_t data[__ARRAY_EMPTY];
} bt_hfp_data_info_t;

/// HFP send audio data info (local pointer)
/* Local BT-task queue payload: accepted buffer is returned on completion. */
typedef struct bt_hfp_send_aud_info
{
    ///
    uint8_t  conidx;
    ///
    uint16_t len;
    ///
    uint8_t *data;
} bt_hfp_send_aud_info_t;

/// AVRCP play status set info
typedef struct bt_avrcp_play_status_info
{
    ///
    uint8_t  conidx;
    ///
    uint8_t  play_status;
} bt_avrcp_play_status_info_t;

/// AVRCP passthrough/vendor press info
typedef struct bt_avrcp_press_info
{
    ///
    uint8_t  conidx;
    ///
    uint8_t  key_type;
    ///
    uint8_t  key_id;
    ///
    uint8_t  key_value;
} bt_avrcp_press_info_t;

/// AVRCP notification register info
typedef struct bt_avrcp_notify_info
{
    ///
    uint8_t  conidx;
    ///
    uint8_t  event_id;
} bt_avrcp_notify_info_t;

/// AVRCP metadata request info
typedef struct bt_avrcp_meta_info
{
    ///
    uint8_t  conidx;
    ///
    uint8_t  info_id;
} bt_avrcp_meta_info_t;

/// AVRCP absolute volume info
typedef struct bt_avrcp_absolute_volume_info
{
    ///
    uint8_t  conidx;
    /// Absolute volume, valid range 0x00 ~ 0x7f.
    uint8_t  volume;
} bt_avrcp_absolute_volume_info_t;

/// GAP auth request info
typedef struct bt_gap_auth_req_info
{
    ///
    uint8_t  conidx;
    ///
    uint8_t  sec_req;
} bt_gap_auth_req_info_t;

/// GAP save link key info
typedef struct bt_gap_save_lk_info
{
    ///
    uint8_t  conidx;
} bt_gap_save_lk_info_t;

/// BT set ASIC CVSD enable info
typedef struct bt_set_asic_cvsd_info
{
    ///
    uint8_t  enable;
} bt_set_asic_cvsd_info_t;

/// A2DP audio send start info
typedef struct bt_aud_a2dp_send_start_info
{
    ///
    uint8_t  conidx;
    ///
    uint8_t  codec;
    ///
    uint8_t  ch;
    ///
    uint16_t sample_rate;
} bt_aud_a2dp_send_start_info_t;

/// A2DP audio send stop info
typedef struct bt_aud_a2dp_send_stop_info
{
    ///
    uint8_t  conidx;
    ///
    uint8_t  status;
} bt_aud_a2dp_send_stop_info_t;

/// A2DP audio send data info (variable length)
typedef struct bt_aud_a2dp_send_data_info
{
    ///
    uint8_t  conidx;
    ///
    uint8_t  frame_num;
    ///
    uint16_t seq;
    ///
    uint16_t len;
    ///
    uint8_t  data[__ARRAY_EMPTY];
} bt_aud_a2dp_send_data_info_t;

/// HFP audio send start info
typedef struct bt_aud_hfp_send_start_info
{
    ///
    uint8_t  conidx;
    ///
    uint8_t  codec_type;
} bt_aud_hfp_send_start_info_t;

/// HFP audio send stop info
typedef struct bt_aud_hfp_send_stop_info
{
    ///
    uint8_t  conidx;
    ///
    uint8_t  reason;
} bt_aud_hfp_send_stop_info_t;

/// HFP audio send data info (variable length)
typedef struct bt_aud_hfp_send_data_info
{
    ///
    uint8_t  conidx;
    ///
    uint8_t  pkt_sta;
    ///
    uint16_t len;
    ///
    uint8_t  data[__ARRAY_EMPTY];
} bt_aud_hfp_send_data_info_t;

typedef struct app_handler_by_user_cb
{
    uint8_t (*cb_app_ble_adv_start_handler)(ble_adv_info_t *adv_info);
    uint8_t (*cb_app_ble_netcfg_bles_send_notify_handler)(ble_net_cfg_info_t *netcfg_info);
} app_handler_by_user_cb_t;

typedef void (*app_bt_close_cmp_cb_t)(uint8_t type, uint8_t status);

/*
 * ENUMERATIONS
 ****************************************************************************************
 */
enum app_adv_type
{
    BLE_ADV_GEN = 0,
    BLE_ADV_GEN_PAIRED,
    BLE_ADV_DIR,
    BLE_ADV_DIR_HDC,
};


/*
 * GLOBAL VARIABLE DECLARATIONS
 ****************************************************************************************
 */
/**
 * Message submission APIs below return 1 when queued, 0 on rejection.
 * Queue acceptance is not protocol completion. These APIs are not ISR-safe.
 * A full queue returns immediately; the caller decides whether to retry.
 * Payloads are copied before return. Voice data must contain exactly 60 bytes.
 */
uint8_t app_ble_hogpd_hid_send(uint8_t conidx, uint8_t report_idx, uint8_t length, uint8_t* value);
uint8_t app_ble_connected_state(uint8_t conidx);
uint8_t app_ble_adv_start(uint8_t adv_id, uint8_t adv_type);
uint8_t app_ble_adv_stop(uint8_t adv_id);
uint8_t app_ble_voice_data_send(uint8_t conidx, uint8_t report_idx, uint8_t length, uint8_t* value);
uint8_t app_bt_open(uint8_t type);
uint8_t app_bt_close(uint8_t type);
uint8_t app_ble_scan_start(uint8_t scan_id);
uint8_t app_ble_scan_param(uint8_t type, uint8_t phy, uint16_t scan_intv, uint16_t scan_win);
uint8_t app_ble_scan_stop(uint8_t scan_id);
uint8_t app_ble_conn(gap_bdaddr_t addr, uint8_t phy, uint16_t conn_intv_min,
                     uint16_t conn_intv_max, uint16_t conn_latency, uint16_t conn_super_to);
uint8_t app_ble_disconnect(uint8_t conidx, uint8_t reason);
uint8_t app_ble_conn_update(uint8_t conidx, uint16_t conn_intv_min,
                            uint16_t conn_intv_max, uint16_t latency, uint16_t super_to);

#if (BT_STACK_PRESENT)
uint8_t app_bt_scan(uint8_t enable);
uint8_t app_bt_inq_start(uint8_t disc_mode, uint8_t max_count);
uint8_t app_bt_inq_start_ex(uint8_t disc_mode, uint8_t max_count, uint8_t inq_len);
uint8_t app_bt_inq_stop(void);
uint8_t app_bt_conn(gap_bdaddr_t addr, uint16_t type, uint16_t clk_off, uint8_t page_scan_rep_mode);
uint8_t app_bt_conn_cancel(void);
uint8_t app_bt_disconnect(uint8_t conidx, uint8_t reason);
/**
 * Queue a Classic peer version read from an RTOS task (not an ISR).
 * Only GAP_INFO_VERSION is supported in this release.
 * Set bt_gap_cb_t.cb_bt_info_ind when enabling Classic GAP first.
 * Returns 1 when queued, 0 on invalid arguments/allocation/queue failure.
 * The info callback runs in the BT task; copy its data before returning.
 * Protocol completion/rejection uses cb_bt_event_cmp(BT_GAPC_GET_PEER_VERSION):
 * status low byte is the error, bits 8..14 are conidx, bit 15 marks GAPC.
 */
uint8_t app_bt_get_peer_info(uint8_t conidx, uint8_t type);

/* Classic profile requests below are copied into the BT task queue. */
uint8_t app_bt_a2dp_enable(uint8_t role, uint8_t aac_support);
uint8_t app_bt_a2dp_connect(uint8_t conidx, uint8_t role);
uint8_t app_bt_a2dp_disconnect(uint8_t conidx);
uint8_t app_bt_a2dp_start(uint8_t conidx);
uint8_t app_bt_a2dp_suspend(uint8_t conidx);
uint8_t app_bt_a2dp_abort(uint8_t conidx);
uint8_t app_bt_a2dp_close(uint8_t conidx);
uint8_t app_bt_a2dp_get_caps(uint8_t role);
uint8_t app_bt_a2dp_set_caps(uint8_t role, const bt_a2dp_meida_caps_cfg_t *caps);

uint8_t app_bt_avrcp_play_status_set(uint8_t conidx, uint8_t play_status);
uint8_t app_bt_avrcp_press(uint8_t conidx, uint8_t key_type, uint8_t key_id, uint8_t key_value);
uint8_t app_bt_avrcp_notify(uint8_t conidx, uint8_t event_id);
uint8_t app_bt_avrcp_meta(uint8_t conidx, uint8_t info_id);
uint8_t app_bt_avrcp_set_absolute_volume(uint8_t conidx, uint8_t volume);
uint8_t app_bt_avrcp_local_volume_set(uint8_t conidx, uint8_t volume);

uint8_t app_bt_hfp_enable(uint8_t role, uint32_t feats);
uint8_t app_bt_hfp_connect(uint8_t conidx, uint8_t peer_role);
uint8_t app_bt_hfp_disconnect(uint8_t conidx);
uint8_t app_bt_hfp_set_codec_type(uint8_t conidx, uint8_t codec_type);
uint8_t app_bt_hfp_call_incoming(uint8_t conidx, uint8_t call_idx);
uint8_t app_bt_hfp_call_start(uint8_t conidx, uint8_t call_idx);
uint8_t app_bt_hfp_call_accept(uint8_t conidx, uint8_t call_idx, uint8_t accept);
uint8_t app_bt_hfp_call_end(uint8_t conidx, uint8_t call_idx);
uint8_t app_bt_hfp_call_add_audio(uint8_t conidx, uint8_t codec_type);
uint8_t app_bt_hfp_call_remove_audio(uint8_t conidx, uint8_t reason);
uint8_t app_bt_hfp_set_bvra(uint8_t conidx, uint8_t vr);
uint8_t app_bt_hfp_send_dtmf(uint8_t conidx, uint8_t code);
uint8_t app_bt_hfp_set_vr_text(uint8_t conidx, uint8_t type, uint16_t len, const uint8_t *data);
uint8_t app_bt_hfp_set_num(uint8_t conidx, uint8_t call_idx, uint16_t len, const uint8_t *data);
uint8_t app_bt_hfp_set_btrh(uint8_t conidx, uint8_t value);
uint8_t app_bt_hfp_set_chld(uint8_t conidx, uint8_t value);
uint8_t app_bt_hfp_set_nrec(uint8_t conidx, uint8_t value);
uint8_t app_bt_hfp_set_speaker_gain(uint8_t conidx, uint8_t gain);
uint8_t app_bt_hfp_get_status(uint8_t conidx, uint8_t status_type);
uint8_t app_bt_hfp_set_status(uint8_t conidx, uint8_t status_type, uint16_t value);
uint8_t app_bt_hfp_send_raw_data(uint8_t conidx, uint16_t len, const uint8_t *data);
#endif

/**
 * @brief Set the priority of a btos task on the local or peer core.
 *
 * @param core     0 = local core (set directly via btos);
 *                 1 = peer core. On dual-core, only CP(host) -> AP(controller)
 *                 is supported (forwarded via mrpc); single-core/AP-core
 *                 returns failure.
 * @param task_id  btos task id, e.g. 1=APP 2=BT 3=AUD 4=AUD_PRO
 *                 (@see btos_task_id).
 * @param priority 0 restores the creation-time default priority;
 *                 1 ~ (configMAX_PRIORITIES-1) sets the new priority.
 *
 * @return 0 on success, non-zero on failure.
 */
uint8_t app_bt_set_task_priority(uint8_t core, btos_task_id task_id, btos_prio priority);

void app_bt_register_close_cmp_cb(app_bt_close_cmp_cb_t cb);
void app_bt_close_cmp_ind(uint8_t type, uint8_t status);



/// @} BT STACK
#endif // BT_APP_API_H_
