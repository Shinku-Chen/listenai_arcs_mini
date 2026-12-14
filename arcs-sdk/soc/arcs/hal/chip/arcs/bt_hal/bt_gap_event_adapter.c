#include <stdint.h>
#include <stdbool.h>

#include "bt_arch_config.h"

#if BT_CFG_LOCAL_HOST

#include "ble_gap.h"
#include "ble_plf_config.h"
#include "bt_stack_cfg.h"
#include "bt_service.h"
#include "bt_ble_if.h"
#include "bt_ble_api.h"
#include "bt_app_api.h"
#if BT_STACK_PRESENT
#include "bt_classic_api.h"
#include "bt_classic_call_api.h"
#include "bt_classic_if.h"
#include "bt_classic_media_api.h"
#endif

#if BT_STACK_PRESENT
extern void bt_stack_classic_cfg_enable(uint16_t status);
#endif

/* Targets may override these user callbacks when they need completion events. */
__attribute__((weak)) void bt_stack_ble_gap_event_cmp(uint8_t operation,
                                                       uint16_t status)
{
    (void)operation;
    (void)status;
}

#if BT_STACK_PRESENT
__attribute__((weak)) void bt_stack_classic_gap_event_cmp(
    enum bt_gapc_operation operation, uint16_t status)
{
    (void)operation;
    (void)status;
}
#endif

static void bt_stack_enable_cmp(uint16_t status)
{
#if !defined(WCN_TYPE_BT_SINGLE)
    bt_stack_ble_enable_cmp(status);
#else
    (void)status;
#endif

#if BT_CFG_IPC_ENABLED && BT_STACK_PRESENT
    bt_stack_classic_cfg_enable(0);
#endif
}

static void bt_stack_key_req(uint8_t conidx, uint8_t key_type, uint32_t key)
{
    (void)key_type;
    (void)key;
    ble_gap_key_cfm(conidx, 1, 123456);
}

static void bt_stack_bond_ind(uint8_t conidx, uint16_t status)
{
    if ((conidx & ~GAP_ENCRYPT_REQ) < BLE_CONNECTION_MAX) {
#if !defined(WCN_TYPE_BT_SINGLE)
        bt_stack_ble_bond_ind(conidx, status);
#endif
    }
#if BT_STACK_PRESENT
    else {
        bt_stack_classic_bond_ind(conidx, status);
    }
#endif
}

static void bt_stack_actv_start_ind(uint8_t type, uint8_t actv_id,
                                    int16_t status)
{
    uint8_t stop_status = (uint8_t)status;

    switch (type) {
    case GAPM_ACTV_TYPE_ADV:
    case GAPM_ACTV_TYPE_SCAN:
    case GAPM_ACTV_TYPE_INIT:
    case GAPM_ACTV_TYPE_PER_SYNC:
#if !defined(WCN_TYPE_BT_SINGLE)
        bt_stack_ble_actv_ind(1, type, actv_id, 1, stop_status);
#endif
        break;
#if BT_STACK_PRESENT
    case GAPM_ACTV_TYPE_DISCOVERY:
    case GAPM_ACTV_TYPE_CONNECT:
        bt_stack_bt_actv_ind(1, type, actv_id, 1, stop_status);
        break;
#endif
    default:
        break;
    }
}

static void bt_stack_actv_stop_ind(uint8_t type, uint8_t actv_id,
                                   int16_t status)
{
    uint8_t requester = (uint8_t)(((uint16_t)status >> 8) & 0xff);
    uint8_t stop_status = (uint8_t)status;

    switch (type) {
    case GAPM_ACTV_TYPE_ADV:
    case GAPM_ACTV_TYPE_SCAN:
    case GAPM_ACTV_TYPE_INIT:
    case GAPM_ACTV_TYPE_PER_SYNC:
#if !defined(WCN_TYPE_BT_SINGLE)
        bt_stack_ble_actv_ind(0, type, actv_id, requester, stop_status);
#endif
        break;
#if BT_STACK_PRESENT
    case GAPM_ACTV_TYPE_DISCOVERY:
    case GAPM_ACTV_TYPE_CONNECT:
        bt_stack_bt_actv_ind(0, type, actv_id, requester, stop_status);
        break;
#endif
    default:
        break;
    }
}

const ble_gap_cb_t bt_stack_gap_cb = {
    .cb_ble_enable_cmp     = bt_stack_enable_cmp,
#if !defined(WCN_TYPE_BT_SINGLE)
    .cb_ble_conn_ind       = bt_stack_ble_conn_ind,
#endif
#if !defined(WCN_TYPE_BT_SINGLE)
    .cb_ble_conn_update    = bt_stack_ble_para_update_ind,
#endif
#if !defined(WCN_TYPE_BT_SINGLE)
    .cb_ble_disc_ind       = bt_stack_ble_disc_ind,
#endif
    .cb_ble_event_cmp      = bt_stack_ble_gap_event_cmp,
    .cb_ble_key_req        = bt_stack_key_req,
    .cb_ble_bond_ind       = bt_stack_bond_ind,
#if !defined(WCN_TYPE_BT_SINGLE)
    .cb_ble_info_ind       = bt_stack_ble_info_ind,
#endif
#if !defined(WCN_TYPE_BT_SINGLE)
    .cb_ble_adv_report_ind = bt_stack_ble_adv_report_ind,
#endif
    .cb_ble_actv_start_ind = bt_stack_actv_start_ind,
    .cb_ble_actv_stop_ind  = bt_stack_actv_stop_ind,
};

#if BT_STACK_PRESENT
static void bt_stack_classic_conn_handle(uint8_t conidx, uint16_t conhdl,
                                         gap_bdaddr_t *peer_addr)
{
#if BT_MUSIC_PRESENT
    bt_stack_if_env_tag_t *stack_env = bt_stack_if_get_env();
    stack_env->bt_music_sniff_exit_pending = 0;
    stack_env->bt_classic_sniff_mode = BT_ACTIVE_MODE;
#endif
    bt_stack_classic_conn_ind(conidx, conhdl, peer_addr);
}

static void bt_stack_classic_disc_handle(uint8_t conidx, uint16_t conhdl,
                                         uint16_t reason)
{
#if BT_MUSIC_PRESENT
    bt_stack_if_env_tag_t *stack_env = bt_stack_if_get_env();
    if(stack_env->bt_classic_conidx == conidx)
    {
        stack_env->bt_music_sniff_exit_pending = 0;
    }
#endif
    bt_stack_classic_disc_ind(conidx, conhdl, reason);
}

static void bt_stack_classic_sniff_handle(uint8_t conidx, uint8_t status,
                                          uint8_t mode, uint16_t interval)
{
#if BT_MUSIC_PRESENT
    bt_stack_if_env_tag_t *stack_env = bt_stack_if_get_env();
    if(stack_env->bt_classic_connected &&
       stack_env->bt_classic_conidx == conidx &&
       (status != 0 || mode == BT_ACTIVE_MODE))
    {
        stack_env->bt_music_sniff_exit_pending = 0;
    }
#endif
    bt_stack_sniff_change_ind(conidx, status, mode, interval);
}

static void bt_stack_classic_gap_event_handle(enum bt_gapc_operation operation,
                                              uint16_t status)
{
#if BT_MUSIC_PRESENT
    bt_stack_if_env_tag_t *stack_env = bt_stack_if_get_env();
    uint8_t conidx = (uint8_t)((status >> 8) & 0x7f);
    uint8_t result = (uint8_t)status;

    if(operation == BT_GAPC_SET_EXIT_SNIFF && result != 0 &&
       stack_env->bt_classic_conidx == conidx)
    {
        stack_env->bt_music_sniff_exit_pending = 0;
        CLOGW("a2dp tx: exit sniff rejected,c:%u,status:0x%02x", conidx, result);
    }
#endif
    bt_stack_classic_gap_event_cmp(operation, status);
}

const bt_gap_cb_t bt_stack_classic_gap_cb = {
    .cb_bt_enable_cmp       = bt_stack_classic_enable_cmp,
    .cb_bt_conn_ind         = bt_stack_classic_conn_handle,
    .cb_bt_disc_ind         = bt_stack_classic_disc_handle,
#if BT_CALL_PRESENT
    .cb_bt_aud_conn_ind     = hfp_aud_start_ind,
    .cb_bt_aud_disc_ind     = hfp_aud_stop_ind,
#endif
    .cb_bt_discover_ind     = bt_stack_classic_discover_ind,
    .cb_bt_sniff_change_ind = bt_stack_classic_sniff_handle,
    .cb_bt_event_cmp        = bt_stack_classic_gap_event_handle,
    .cb_bt_info_ind         = bt_stack_classic_info_ind,
};
#endif

#endif /* BT_CFG_LOCAL_HOST */
