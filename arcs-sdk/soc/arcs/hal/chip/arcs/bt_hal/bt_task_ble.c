#include "bt_stack_cfg.h"
#include "bt_task_dispatch.h"
#include "bt_service.h"
#include "bt_ble_api.h"
#include "bt_app_api.h"
#include "bt_app_handlers.h"
#include "ble_gap.h"
#include "ble_plf_config.h"


#if (BLE_HOST_PRESENT) && !defined(WCN_TYPE_BT_SINGLE) && !defined(MFG_RAM_TEST)
bt_task_event_result_t bt_task_ble_handle(const btos_event_t *event, uint8_t *msg_free)
{
    (void)msg_free;
    bt_task_event_result_t result = BT_TASK_EVENT_HANDLED;
    if (event == NULL || event->msg_body == NULL) {
        return BT_TASK_EVENT_NOT_HANDLED;
    }
    switch (event->msg_body->msg_id) {
    case BT_OS_SCAN_START_EVT: {
        ble_scan_info_t *info = (ble_scan_info_t *)event->msg_body->param;
        if (info->scan_param_dft) {
            bt_stack_ble_scan_start(GAP_SCAN_ID_0, BLE_SCAN_TYPE, BLE_SCAN_PHY,
                                    BLE_SCAN_INTV, BLE_SCAN_WIN);
        } else {
            bt_stack_ble_scan_start(GAP_SCAN_ID_0, info->scan_type, info->scan_phy,
                                    info->scan_intv, info->scan_win);
        }
        break;
    }
    case BT_OS_SCAN_STOP_EVT:
        bt_stack_ble_scan_stop(GAP_ADV_ID_0);
        break;
    case BT_OS_PER_SYNC_START_EVT: {
        gap_per_adv_bdaddr_t addr = {{0x0d, 0xe1, 0x0a, 0xe8, 0x07, 0xc0}, 0x00, 0x00};
        if (event->msg_body->param_len == 0) {
            bt_stack_ble_pre_sync_start(GAPM_PER_SYNC_TYPE_GENERAL, &addr,
                                        GAPM_REPORT_ADV_EN_BIT | GAPM_REPORT_BIGINFO_EN_BIT,
                                        0x00, 100);
        }
        break;
    }
    case BT_OS_PER_SYNC_STOP_EVT:
        bt_stack_ble_pre_sync_stop();
        break;
    case BT_OS_ADV_START_EVT:
        app_ble_adv_start_handler((ble_adv_info_t *)event->msg_body->param);
        break;
    case BT_OS_ADV_STOP_EVT:
        app_ble_adv_stop_handler((ble_adv_info_t *)event->msg_body->param);
        break;
    case BT_OS_CONNECT_EVT:
        app_ble_conn_handler((ble_conn_info_t *)event->msg_body->param);
        break;
    case BT_OS_CONNECT_UPDATE_EVT: {
        ble_conn_update_info_t *info = (ble_conn_update_info_t *)event->msg_body->param;
        bt_stack_ble_conn_update(info->conhdl, info->intv_min, info->intv_max,
                                 info->latency, info->time_out);
        break;
    }
    case BT_OS_HID_SEND_EVT:
        app_ble_hogpd_hid_send_handler((ble_hogpd_info_t *)event->msg_body->param);
        break;
    case BT_OS_VOICE_DATA_SEND_EVT:
        app_ble_voice_data_send_handler((ble_hogpd_info_t *)event->msg_body->param);
        break;
    case BT_OS_NET_CFG_SEND_EVT:
        app_ble_netcfg_bles_send_notify_handler((ble_net_cfg_info_t *)event->msg_body->param);
        break;
    case BT_OS_BLE_ADD_WLIST_EVT:
        bt_stack_ble_add_paired_to_wlist();
        break;
    case BT_OS_BLE_ADD_RLIST_EVT:
        ble_gap_add_paired_rpa_to_rlist();
        break;
    case BT_OS_DISCONNECT_EVT: {
        ble_disconn_info_t *info = (ble_disconn_info_t *)event->msg_body->param;
        if (info->conidx < BLE_CONNECTION_MAX) {
            bt_stack_ble_disconnect(info->conidx, info->reason);
            break;
        }
        result = BT_TASK_EVENT_NOT_HANDLED;
        break;
    }
    default:
        result = BT_TASK_EVENT_NOT_HANDLED;
        break;
    }
    return result;
}
#endif
