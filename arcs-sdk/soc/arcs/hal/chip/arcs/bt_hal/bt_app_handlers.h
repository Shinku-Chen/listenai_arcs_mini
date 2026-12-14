/* Internal handlers executed by the BT task. */
#ifndef BT_APP_HANDLERS_H_
#define BT_APP_HANDLERS_H_

#include "bt_app_api.h"

typedef struct {
    uint8_t conidx;
    uint8_t type;
} bt_peer_info_req_t;

void app_bt_get_peer_info_handler(const bt_peer_info_req_t *info);

uint8_t app_ble_adv_start_handler(ble_adv_info_t *adv_info);
uint8_t app_ble_adv_stop_handler(ble_adv_info_t *adv_info);
uint8_t app_ble_conn_handler(ble_conn_info_t *conn_info);
uint8_t app_ble_hogpd_hid_send_handler(ble_hogpd_info_t *hogpd_info);
uint8_t app_ble_voice_data_send_handler(ble_hogpd_info_t *hogpd_info);
uint8_t app_ble_netcfg_bles_send_notify_handler(ble_net_cfg_info_t *netcfg_info);

#endif
