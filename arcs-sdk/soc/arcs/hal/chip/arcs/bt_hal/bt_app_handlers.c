/* BT task handlers; public queue submission stays in bt_app_api.c. */
#include <string.h>
#include "bt_stack_cfg.h"
#include "bt_service.h"
#include "bt_ble_api.h"
#include "bt_app_handlers.h"
#include "ble_plf_config.h"
#include "nvs.h"

#ifndef APP_SCNRSP_DATA
#define APP_SCNRSP_DATA "\x03\x19\xC1\x03\x08\xFF\x49\x46\x4C\x59\x20\x52\x43"
#endif

#if BT_STACK_PRESENT
void app_bt_get_peer_info_handler(const bt_peer_info_req_t *info)
{
    /* Rejection and asynchronous completion use the registered GAP callback. */
    bt_gap_get_peer_info(info->conidx, info->type);
}
#endif

#if (BLE_HOST_PRESENT) && !defined(WCN_TYPE_BT_SINGLE) && !defined(MFG_RAM_TEST)
extern app_handler_by_user_cb_t app_bt_user_handler;
extern const uint8_t adv_user_data[];
extern const uint8_t adv_user_data_size;
extern uint8_t bt_stack_nvs_get(uint8_t param_id, uint8_t *length, uint8_t *buf);

uint8_t app_ble_adv_start_handler(ble_adv_info_t *adv_info)
{
    if(app_bt_user_handler.cb_app_ble_adv_start_handler)
    {
        return app_bt_user_handler.cb_app_ble_adv_start_handler(adv_info);
    }
    else
    {
        uint8_t status = 0;
        CLOGD("app_ble_adv_start_handler:%d", adv_info->adv_type);

        ble_adv_cfg_t adv_param;
        memset(&adv_param, 0x00, sizeof(ble_adv_cfg_t));
        adv_param.adv_id = adv_info->adv_id;
        adv_param.adv_type = GAPM_ADV_TYPE_LEGACY;
        adv_param.intv_min = BLE_ADV_MIN;
        adv_param.intv_max = BLE_ADV_MAX;

        switch(adv_info->adv_type)
        {
            case BLE_ADV_GEN :
            case BLE_ADV_GEN_PAIRED :
            {
                adv_param.disc_mode = GAPM_ADV_MODE_GEN_DISC;
                adv_param.flags = GAPM_ADV_PROP_CONNECTABLE | GAPM_ADV_PROP_SCANNABLE;
                adv_param.adv_filter = GAP_ADV_SCAN_ANY_CON_ANY;
            #if (ADV_USER_DATA)
                adv_param.adv_param.gen_adv.user_data_len = adv_user_data_size;
                adv_param.adv_param.gen_adv.user_data = (uint8_t*)adv_user_data;
            #else
                adv_param.adv_param.gen_adv.user_data_len = 0;
            #endif
                adv_param.adv_param.gen_adv.rsp_data_len = sizeof(APP_SCNRSP_DATA) - 1;
                adv_param.adv_param.gen_adv.rsp_data = (uint8_t*)APP_SCNRSP_DATA;
            #if WHITE_LIST_ADV_ENABLE
                if(adv_info->adv_type == BLE_ADV_GEN_PAIRED)
                {
                    adv_param.adv_filter = GAP_ADV_SCAN_WLST_CON_WLST;
                }
            #endif
                CLOGD("adv user_data_len:%d", adv_param.adv_param.gen_adv.user_data_len);
                bt_stack_ble_adv_start(&adv_param);
            }break;
            case BLE_ADV_DIR :
            {
                uint16_t len = 6;
                if(bt_stack_nvs_get(NVS_ID_PEER_ADDRESS, (uint8_t*)&len, adv_param.adv_param.dir_adv.peer_addr) == NVDS_OK) 
                {
                    adv_param.disc_mode = GAPM_ADV_MODE_NON_DISC;
                    adv_param.flags = GAPM_ADV_PROP_CONNECTABLE | GAPM_ADV_PROP_DIRECTED;
                    adv_param.adv_filter = GAP_ADV_SCAN_ANY_CON_WLST;

                    bt_stack_ble_adv_start(&adv_param);
                }
                else
                {
                    status = 0x01;
                    CLOGW("dir adv fail, no peer!");
                }
            }break;
            case BLE_ADV_DIR_HDC :
            {
                uint16_t len = 6;
                if(bt_stack_nvs_get(NVS_ID_PEER_ADDRESS, (uint8_t*)&len, adv_param.adv_param.dir_adv.peer_addr) == NVDS_OK) 
                {
                    adv_param.disc_mode = GAPM_ADV_MODE_NON_DISC;
                    adv_param.flags = GAPM_ADV_PROP_CONNECTABLE | GAPM_ADV_PROP_DIRECTED | GAPM_ADV_PROP_HDC;
                    adv_param.adv_filter = GAP_ADV_SCAN_ANY_CON_ANY;

                    bt_stack_ble_adv_start(&adv_param);
                }
                else
                {
                    status = 0x02;
                    CLOGW("hdc adv fail, no peer!");
                }

            }break;
        }
        return status;
    }
}

uint8_t app_ble_adv_stop_handler(ble_adv_info_t *adv_info)
{
    bt_stack_ble_adv_stop(adv_info->adv_id);
    return 0;
}

uint8_t app_ble_conn_handler(ble_conn_info_t *conn_info)
{
    uint8_t status = 0;
    bt_stack_ble_connect(conn_info->addr, conn_info->phy, conn_info->conn_intv_min, conn_info->conn_intv_max, conn_info->conn_latency, conn_info->conn_super_to);
    return status;
}


uint8_t app_ble_hogpd_hid_send_handler(ble_hogpd_info_t *hogpd_info)
{
    //CLOGD("app hid s hdl,idx:%d, len:%d", hogpd_info->report_idx, hogpd_info->len);
    return bt_stack_ble_hid_send(hogpd_info->conidx, hogpd_info->report_idx, hogpd_info->len, hogpd_info->value);
}

uint8_t app_ble_voice_data_send_handler(ble_hogpd_info_t *hogpd_info)
{
    /* This demo transports exactly three 20-byte HID reports. */
    if(hogpd_info->len != 60)
    {
        return 1;
    }
    //static uint32_t time1 = 0, time2 = 0;
    uint8_t status = 0;

    //CLOGD("voc r:%d", voice_cnt_r++);
    //time1 = co_time_us_get();
    //CLOGD("app hid s hdl,idx:%d, len:%d", hogpd_info->report_idx, hogpd_info->len);
    status = bt_stack_ble_hid_send(hogpd_info->conidx, hogpd_info->report_idx, 20, &hogpd_info->value[0]);
    status = bt_stack_ble_hid_send(hogpd_info->conidx, hogpd_info->report_idx, 20, &hogpd_info->value[20]);
    status = bt_stack_ble_hid_send(hogpd_info->conidx, hogpd_info->report_idx, 20, &hogpd_info->value[40]);
    //time2 = co_time_us_get();
    //CLOGD("voc r:%d t:%d", voice_cnt_r_c++, time2 - time1);
    return status;
}

uint8_t app_ble_netcfg_bles_send_notify_handler(ble_net_cfg_info_t *netcfg_info)
{
    uint8_t status = 0;

    if(app_bt_user_handler.cb_app_ble_netcfg_bles_send_notify_handler)
    {
        return app_bt_user_handler.cb_app_ble_netcfg_bles_send_notify_handler(netcfg_info);
    }
    return status;
}

#endif
