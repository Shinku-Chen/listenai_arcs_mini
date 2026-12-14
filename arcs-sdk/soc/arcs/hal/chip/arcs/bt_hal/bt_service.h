/**
 ****************************************************************************************
 *
 * @file bt_service.h
 *
 * @brief Public Bluetooth service/task interface.
 *
 * Copyright (C) ListenAI 2020-2099
 *
 *
 ****************************************************************************************
 */

#ifndef BT_SERVICE_H_
#define BT_SERVICE_H_

/*
 * INCLUDE FILES
 ****************************************************************************************
 */
#include "os_task_init.h"
#include "bt_arch_config.h"
#include "ble_gap.h"

#define MAX_DISCOVER_DEVICE     (8)
#ifndef BT_STACK_CLASSIC_BIG_ACL_SEND_MAX
#define BT_STACK_CLASSIC_BIG_ACL_SEND_MAX   (5)
#endif
#ifndef BT_STACK_A2DP_TX_PENDING_MAX
#define BT_STACK_A2DP_TX_PENDING_MAX        BT_STACK_CLASSIC_BIG_ACL_SEND_MAX
#endif
#ifndef BT_STACK_HFP_TX_PENDING_MAX
#define BT_STACK_HFP_TX_PENDING_MAX         (5)
#endif
/// Active classic BT role; defaults to sink, a target's bt_stack_cfg.h
/// may override (to BT_STACK_CLASSIC_SOURCE) before this header is included.
/// The SINK/SOURCE enumeration is fixed in bt_arch_config.h.
#ifndef BT_STACK_CLASSIC_ROLE
#define BT_STACK_CLASSIC_ROLE               (BT_STACK_CLASSIC_SINK)
#endif
/*
 * DEFINES
 ****************************************************************************************
 */
#if BT_CALL_PRESENT
#define BT_CALL_SCO_STATE_IDLE       (0)
#define BT_CALL_SCO_STATE_OPENING    (1)
#define BT_CALL_SCO_STATE_OPENED     (2)
#endif

 enum bt_state
 {
     BT_STATE_CLOSED               = 0x00,
     BT_STATE_CLOSING_WAIT_DIS     = 0x01,
     BT_STATE_CLOSING_WAIT_CTRL    = 0x02,
     
     BT_STATE_OPENING_WAITE_CTRL   = 0x03,
     BT_STATE_OPENING_WAITE_HOST   = 0x04,
     BT_STATE_OPENED               = 0x05,
 };

 typedef struct bt_if_scan_dev
 {
     gap_bdaddr_t                addr;
     int8_t                      rssi;
     uint8_t                     flag;
     struct gap_adv_report_data  rep_data;
 }bt_if_scan_dev_t;
 
 typedef struct bt_if_discover_dev
 {
     gap_bdaddr_t            addr;
     int8_t                  rssi;
     uint8_t                 mode;
     uint32_t                cod;
     struct gap_dev_name     name;
 }bt_if_discover_dev_t;
 
 typedef struct bt_if_bond
 {
     gap_bdaddr_t            addr;
 }bt_if_bond_dev_t;

enum bt_classic_role_switch_state
{
    BT_CLASSIC_ROLE_SWITCH_IDLE,
    BT_CLASSIC_ROLE_SWITCH_WAIT_COMPLETE,
    BT_CLASSIC_ROLE_SWITCH_RETRY_WAIT,
};

/// Classic connection procedure state shared by the BT task and profile layer.
/// The timer handle remains private to the application because it is an RTOS
/// implementation detail, while the procedure state belongs to the BT stack
/// environment and must follow the active ACL connection.
typedef struct bt_classic_conn_env
{
    uint8_t profile_connect_pending;
    uint8_t auth_ready;
    uint8_t role_switch_state;   ///< enum bt_classic_role_switch_state
    uint8_t role_switch_retries; ///< Retransmitted commands, excluding the first.
} bt_classic_conn_env_t;

 /// bt stack if environment variable
typedef struct bt_stack_if_env_tag
{
    ///bt open or close state @see enum bt_state
    uint8_t    bt_open;
#if BT_CFG_LOCAL_HOST
    /// Close request type and completion status reported to the application.
    uint8_t    bt_close_type;
    uint8_t    bt_close_status;
#endif

    uint8_t    bt_ble_connected;
    uint8_t    bt_ble_conidx;
    uint8_t    bt_ble_encryption;
    uint8_t    bt_notify_pending_num;
    uint16_t   bt_hid_send_cnt;
    //bt_if_bond_dev_t *ble_dev_list[MAX_BOND_BLE_DEVICE];
    bt_if_scan_dev_t *scan_list[MAX_DISCOVER_DEVICE];
    bt_gap_peer_info_t bt_ble_peer_info;
#if BT_STACK_PRESENT
    uint8_t    bt_role;
    ///need connect hfp & a2dp by self.
    uint8_t    bt_init_connect;
    uint8_t    bt_classic_connected;
    uint8_t    bt_classic_conidx;
    uint8_t    bt_classic_bond;
    uint8_t    bt_classic_a2dp_connected;
    uint8_t    bt_classic_avrcp_connected;
    uint8_t    bt_classic_hfp_connected;
    bt_classic_conn_env_t classic_conn;
    ///bt mode @see enum bt_sniff_mode
    uint8_t    bt_classic_sniff_mode;
    bt_if_discover_dev_t *discover_list[MAX_DISCOVER_DEVICE];
    //bt_if_bond_dev_t     *classic_dev_list[MAX_BOND_CLASSIC_DEVICE];
#if BT_MUSIC_PRESENT
    uint8_t  bt_a2dp_connect_error_cnt;
    uint16_t bt_music_tx_pending;
    uint16_t bt_music_full;
    uint8_t bt_music_sniff_exit_pending;
    /// AVRCP Target state owned by this device.
    uint8_t  bt_avrcp_local_volume;
    uint8_t  bt_avrcp_local_volume_before_mute;
    uint8_t  bt_avrcp_local_play_status;
    /// AVRCP Target state reported by the peer while this device acts as Controller.
    uint8_t  bt_avrcp_peer_volume;
    uint8_t  bt_avrcp_peer_play_status;
    uint8_t  bt_avrcp_absolute_volume_support;
#endif
#if BT_CALL_PRESENT
    uint8_t  bt_hfp_connect_error_cnt;
    uint16_t bt_call_tx_pending;
    uint8_t  bt_call_codec_type;
    uint8_t  bt_call_sco_state;
    uint8_t  bt_call_volume;
#endif
    uint8_t  bt_testmode; //0 exit test mode 1 enter test mode

#endif
} bt_stack_if_env_tag_t;
 
/*
 * ENUMERATIONS
 ****************************************************************************************
 */

/*
 * GLOBAL VARIABLE DECLARATIONS
 ****************************************************************************************
 */
void bt_stack_if_init(uint8_t type);
uint8_t bt_stack_if_msg_handle(btos_event_t* msg);
uint8_t bt_stack_if_user_schedule(void);
uint8_t bt_send_schedule_notify(void);
uint8_t bt_send_schedule_notify_isr(void);
bt_stack_if_env_tag_t *bt_stack_if_get_env(void);
os_task_cb_t *bt_stack_if_get_cb(void);
void bt_rcv_schedule_notify(void);
uint8_t bt_stack_nvs_get(uint8_t param_id, uint8_t * lengthPtr, uint8_t *buf);
uint8_t bt_stack_nvs_set(uint8_t param_id, uint8_t length, uint8_t *buf);
uint8_t bt_stack_nvs_del(uint8_t param_id);
uint8_t bt_stack_if_close_discon(uint8_t type);
void bt_stack_if_close_error(uint8_t conidx, uint8_t status);

/// @} BT OS TASK
#endif // BT_SERVICE_H_
