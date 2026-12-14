/*
 * bt_app_if.c
 *
 *  bt stack interface functions
 */

/*
 * INCLUDES
 ****************************************************************************************
 */
#include <string.h>
#include <assert.h>
#include <stdlib.h>    // standard lib functions
#include <stddef.h>    // standard definitions
#include <stdint.h>    // standard integer definition
#include <stdbool.h>   // boolean definition

#include "log_print.h"
#include "nvs.h"

//#include "plf.h"
#include "bt_config.h"

#include "ble_task.h"
#include "ble_drv.h"
#include "ble_plf_config.h"
#include "ble_gap.h"
#include "ble_prf.h"

#include "bt_stack_cfg.h"
#include "bt_ble_if.h"
#include "bt_app_if.h"
#include "bt_os_task.h"

#include "bt_stack_hal.h"
#include "bt_app_hal.h"
#include "bt_storage_port.h"
#include "lisa_bluetooth.h"
#include "ble_adv_data.h"

#include "hogpd_msg.h"
#include "hogpd.h"
#include "bass.h"
#include "diss.h"
#if defined(CONFIG_LISA_BLUETOOTH_BUILD_NETCFG_BLE_SERVER) || defined(CONFIG_BLE_PROFILE_NETCFG_BLES)
#include "netcfg_bles.h"
#endif
#include "bt_ble_hal.h"

/*
 * LOCAL FUNCTIONS DECLARATION
 ****************************************************************************************
 */

/*
 * LOCAL VARIABLES
 ****************************************************************************************
 */


/*
 * GLOBAL VARIABLES
 ****************************************************************************************
 */
extern app_handler_by_user_cb_t app_bt_user_handler;

static const uint8_t default_adv_data[] = {
    BLE_AD_FLAGS(GAP_AD_TYPE_FLAGS_GENERAL | GAP_AD_TYPE_FLAGS_BREDR_NOT_SUPPORTED),
    BLE_AD_COMPLETE_NAME(2, 'P', 'G'),
};

static const uint8_t default_scan_rsp_data[] = {
    BLE_AD_UUID16_COMPLETE(2, 0x12, 0x18),
};

__attribute__((weak))
const uint8_t* lisa_bt_get_adv_data(uint8_t *len)
{
    *len = sizeof(default_adv_data);
    return default_adv_data;
}

__attribute__((weak))
const uint8_t* lisa_bt_get_scan_rsp_data(uint8_t *len)
{
    *len = sizeof(default_scan_rsp_data);
    return default_scan_rsp_data;
}

/*
 * LOCAL FUNCTIONS
 ****************************************************************************************
 */
 
/**
 ****************************************************************************************
 * @brief initialize platform
 *
 *
 ****************************************************************************************
 */

/*
 * GLOBAL FUNCTIONS
 ****************************************************************************************
 */

#if defined(CONFIG_LISA_BLUETOOTH_BUILD_NETCFG_BLE_SERVER) || defined(CONFIG_BLE_PROFILE_NETCFG_BLES)
uint8_t app_ble_netcfg_bles_send_notify_user_handler(ble_net_cfg_info_t *netcfg_info)
{
    uint8_t status = 0;
    status = ble_netcfg_bles_send_notify(netcfg_info->conidx, netcfg_info->op, netcfg_info->status);

    return status;
}
#endif

#if (BLE_HOST_PRESENT) && !defined(WCN_TYPE_BT_SINGLE) && !defined(MFG_RAM_TEST)
static uint8_t app_ble_adv_start_user_handler(ble_adv_info_t *adv_info)
{
    uint8_t status = 0;
    ble_adv_cfg_t adv_param;

    if (adv_info == NULL) {
        return 0x01;
    }

    memset(&adv_param, 0x00, sizeof(ble_adv_cfg_t));
    adv_param.adv_id = adv_info->adv_id;
    adv_param.adv_type = GAPM_ADV_TYPE_LEGACY;
    adv_param.intv_min = BLE_ADV_MIN;
    adv_param.intv_max = BLE_ADV_MAX;

    switch (adv_info->adv_type) {
    case BLE_ADV_GEN:
    case BLE_ADV_GEN_PAIRED: {
        uint8_t adv_data_len = 0;
        const uint8_t *adv_data = lisa_bt_get_adv_data(&adv_data_len);
        uint8_t rsp_data_len = 0;
        const uint8_t *rsp_data = lisa_bt_get_scan_rsp_data(&rsp_data_len);

        adv_param.disc_mode = GAPM_ADV_MODE_GEN_DISC;
        adv_param.flags = GAPM_ADV_PROP_CONNECTABLE | GAPM_ADV_PROP_SCANNABLE;
        adv_param.adv_filter = GAP_ADV_SCAN_ANY_CON_ANY;
        adv_param.adv_param.gen_adv.user_data_len = adv_data_len;
        adv_param.adv_param.gen_adv.user_data = (uint8_t *)adv_data;
        adv_param.adv_param.gen_adv.rsp_data_len = rsp_data_len;
        adv_param.adv_param.gen_adv.rsp_data = (uint8_t *)rsp_data;
#if WHITE_LIST_ADV_ENABLE
        if (adv_info->adv_type == BLE_ADV_GEN_PAIRED) {
            adv_param.adv_filter = GAP_ADV_SCAN_WLST_CON_WLST;
        }
#endif
        CLOGI("ble adv start: id=%u type=%u adv_len=%u rsp_len=%u",
              adv_info->adv_id, adv_info->adv_type, adv_data_len, rsp_data_len);
        bt_stack_ble_adv_start(&adv_param);
        break;
    }
    case BLE_ADV_DIR: {
        uint8_t len = GAP_BD_ADDR_LEN;
        if (bt_stack_nvs_get(NVS_ID_PEER_ADDRESS, &len, adv_param.adv_param.dir_adv.peer_addr) == NVDS_OK) {
            adv_param.disc_mode = GAPM_ADV_MODE_NON_DISC;
            adv_param.flags = GAPM_ADV_PROP_CONNECTABLE | GAPM_ADV_PROP_DIRECTED;
            adv_param.adv_filter = GAP_ADV_SCAN_ANY_CON_WLST;
            bt_stack_ble_adv_start(&adv_param);
        } else {
            status = 0x01;
            CLOGW("dir adv fail, no peer!");
        }
        break;
    }
    case BLE_ADV_DIR_HDC: {
        uint8_t len = GAP_BD_ADDR_LEN;
        if (bt_stack_nvs_get(NVS_ID_PEER_ADDRESS, &len, adv_param.adv_param.dir_adv.peer_addr) == NVDS_OK) {
            adv_param.disc_mode = GAPM_ADV_MODE_NON_DISC;
            adv_param.flags = GAPM_ADV_PROP_CONNECTABLE | GAPM_ADV_PROP_DIRECTED | GAPM_ADV_PROP_HDC;
            adv_param.adv_filter = GAP_ADV_SCAN_ANY_CON_ANY;
            bt_stack_ble_adv_start(&adv_param);
        } else {
            status = 0x02;
            CLOGW("hdc adv fail, no peer!");
        }
        break;
    }
    default:
        status = 0x01;
        break;
    }
    return status;
}
#endif

void app_user_bt_handler_init(void)
{
    memset(&app_bt_user_handler, 0x00, sizeof(app_bt_user_handler));
#if (BLE_HOST_PRESENT) && !defined(WCN_TYPE_BT_SINGLE) && !defined(MFG_RAM_TEST)
    app_bt_user_handler.cb_app_ble_adv_start_handler = app_ble_adv_start_user_handler;
#endif
#if defined(CONFIG_LISA_BLUETOOTH_BUILD_NETCFG_BLE_SERVER) || defined(CONFIG_BLE_PROFILE_NETCFG_BLES)
    app_bt_user_handler.cb_app_ble_netcfg_bles_send_notify_handler = app_ble_netcfg_bles_send_notify_user_handler;
#endif
}

/* Classic BT callbacks (bt_a2dp_cb, bt_hfp_cb, bt_avrcp_cb, GAP callbacks)
 * are provided by bt_classic_user.c - do NOT duplicate here.
 */

__attribute__((weak))
void atcmd_ble_enc_clear_send(void)
{
}
