/*
 * bt_app_api.c - application-facing Bluetooth API implementation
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

#include "ble_task.h"
#include "ble_drv.h"
#include "ble_plf_config.h"
#include "ble_gap.h"
#include "ble_prf.h"

#include "bt_stack_cfg.h"
#include "bt_ble_if.h"
#include "bt_app_if.h"
#include "bt_os_task.h"

#include "bt_service.h"
#include "bt_app_api.h"
#include "bt_app_handlers.h"
#include "bt_ble_api.h"
#include "bt_ipc_api.h"

#if (BLE_HOST_PRESENT) && !defined(WCN_TYPE_BT_SINGLE) && !defined(MFG_RAM_TEST)
#include "hogpd_msg.h"
#include "hogpd.h"
#include "bass.h"
#include "diss.h"
#endif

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
app_handler_by_user_cb_t app_bt_user_handler;
static app_bt_close_cmp_cb_t s_app_bt_close_cmp_cb;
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

/* Queue ownership transfers only on success. Never block the BT task on its
 * own queue; callers may retry a rejected request from their application task. */
static uint8_t app_bt_send_event(btos_event_t *event)
{
    uint8_t status = btos_send_event(OS_TASK_ID_BT, event, BTOS_TASK_NO_DELAY);
    if(!status)
    {
        btos_free(event->msg_body);
    }
    return status;
}

static uint8_t app_bt_submit(uint16_t msg_id, const void *payload, uint16_t payload_len)
{
    btos_event_t event;
    if(payload_len > UINT16_MAX - sizeof(btos_msg_t))
    {
        return 0;
    }
    uint16_t event_len = sizeof(btos_msg_t) + payload_len;

    event.msg_body = btos_malloc(event_len);
    if(event.msg_body == NULL)
    {
        return 0;
    }
    memset(event.msg_body, 0, event_len);
    event.msg_body->msg_id = msg_id;
    event.msg_body->param_len = payload_len;
    if(payload_len != 0 && payload != NULL)
    {
        memcpy(event.msg_body->param, payload, payload_len);
    }
    return app_bt_send_event(&event);
}

void app_bt_register_close_cmp_cb(app_bt_close_cmp_cb_t cb)
{
    s_app_bt_close_cmp_cb = cb;
}

void app_bt_close_cmp_ind(uint8_t type, uint8_t status)
{
    CLOGD("app_bt_close_cmp_ind:%d,%d", type, status);
    if (s_app_bt_close_cmp_cb) {
        s_app_bt_close_cmp_cb(type, status);
    }
}
 
uint8_t app_bt_open(uint8_t type)
{
    uint8_t status = 0;

    btos_event_t ev;
    bt_open_info_t *open_info;
    uint16_t ev_len = sizeof(btos_msg_t) + sizeof(bt_open_info_t);

    ev.msg_body = btos_malloc(ev_len);
    if(ev.msg_body == NULL)
    {
        return 0;
    }
    memset(ev.msg_body, 0, ev_len);
    ev.msg_body->msg_id = BT_OS_OPEN_EVT;
    ev.msg_body->param_len = ev_len;

    open_info = (bt_open_info_t *)ev.msg_body->param;
    open_info->type = type;

    CLOGD("app_bt_open:%d", type);

    status = app_bt_send_event(&ev);
    return status;
}

uint8_t app_bt_close(uint8_t type)
{
    uint8_t status = 0;

    btos_event_t ev;
    bt_open_info_t *open_info;
    uint16_t ev_len = sizeof(btos_msg_t) + sizeof(bt_open_info_t);

    ev.msg_body = btos_malloc(ev_len);
    if(ev.msg_body == NULL)
    {
        return 0;
    }
    memset(ev.msg_body, 0, ev_len);
    ev.msg_body->msg_id = BT_OS_CLOSE_EVT;
    ev.msg_body->param_len = ev_len;

    open_info = (bt_open_info_t *)ev.msg_body->param;
    open_info->type = type;

    CLOGD("app_bt_close:%d", type);

    status = app_bt_send_event(&ev);
    return status;

}

#if BT_STACK_PRESENT
uint8_t app_bt_a2dp_enable(uint8_t role, uint8_t aac_support)
{
    bt_a2dp_enable_info_t info = {role, aac_support};
    return app_bt_submit(BT_OS_A2DP_ENABLE_EVT, &info, sizeof(info));
}

uint8_t app_bt_a2dp_connect(uint8_t conidx, uint8_t role)
{
    bt_a2dp_connect_info_t info = {conidx, role};
    return app_bt_submit(BT_OS_A2DP_CONNECT_EVT, &info, sizeof(info));
}

static uint8_t app_bt_a2dp_con_submit(uint16_t msg_id, uint8_t conidx)
{
    bt_a2dp_start_info_t info = {conidx};
    return app_bt_submit(msg_id, &info, sizeof(info));
}

uint8_t app_bt_a2dp_disconnect(uint8_t conidx)
{
    return app_bt_a2dp_con_submit(BT_OS_A2DP_DISCONNECT_EVT, conidx);
}

uint8_t app_bt_a2dp_start(uint8_t conidx)
{
    return app_bt_a2dp_con_submit(BT_OS_A2DP_START_EVT, conidx);
}

uint8_t app_bt_a2dp_suspend(uint8_t conidx)
{
    return app_bt_a2dp_con_submit(BT_OS_A2DP_SUSPEND_EVT, conidx);
}

uint8_t app_bt_a2dp_abort(uint8_t conidx)
{
    return app_bt_a2dp_con_submit(BT_OS_A2DP_ABORT_EVT, conidx);
}

uint8_t app_bt_a2dp_close(uint8_t conidx)
{
    return app_bt_a2dp_con_submit(BT_OS_A2DP_CLOSE_EVT, conidx);
}

uint8_t app_bt_a2dp_get_caps(uint8_t role)
{
    bt_a2dp_caps_info_t info = {0};
    info.role = role;
    return app_bt_submit(BT_OS_A2DP_GET_CAPS_EVT, &info, sizeof(info));
}

uint8_t app_bt_a2dp_set_caps(uint8_t role, const bt_a2dp_meida_caps_cfg_t *caps)
{
    bt_a2dp_caps_info_t info = {0};
    if(caps == NULL)
    {
        return 0;
    }
    info.role = role;
    info.caps = *caps;
    return app_bt_submit(BT_OS_A2DP_SET_CAPS_EVT, &info, sizeof(info));
}

uint8_t app_bt_avrcp_play_status_set(uint8_t conidx, uint8_t play_status)
{
    bt_avrcp_play_status_info_t info = {conidx, play_status};
    return app_bt_submit(BT_OS_AVRCP_PLAY_STATUS_SET_EVT, &info, sizeof(info));
}

uint8_t app_bt_avrcp_press(uint8_t conidx, uint8_t key_type, uint8_t key_id, uint8_t key_value)
{
    bt_avrcp_press_info_t info = {conidx, key_type, key_id, key_value};
    return app_bt_submit(BT_OS_AVRCP_PRESS_EVT, &info, sizeof(info));
}

uint8_t app_bt_avrcp_notify(uint8_t conidx, uint8_t event_id)
{
    bt_avrcp_notify_info_t info = {conidx, event_id};
    return app_bt_submit(BT_OS_AVRCP_NOTIFY_EVT, &info, sizeof(info));
}

uint8_t app_bt_avrcp_meta(uint8_t conidx, uint8_t info_id)
{
    bt_avrcp_meta_info_t info = {conidx, info_id};
    return app_bt_submit(BT_OS_AVRCP_META_EVT, &info, sizeof(info));
}

uint8_t app_bt_avrcp_set_absolute_volume(uint8_t conidx, uint8_t volume)
{
    bt_avrcp_absolute_volume_info_t info = {conidx, (uint8_t)(volume & 0x7f)};
    return app_bt_submit(BT_OS_AVRCP_SET_ABSOLUTE_VOLUME_EVT, &info, sizeof(info));
}

uint8_t app_bt_avrcp_local_volume_set(uint8_t conidx, uint8_t volume)
{
    bt_avrcp_absolute_volume_info_t info = {conidx, (uint8_t)(volume & 0x7f)};
    return app_bt_submit(BT_OS_AVRCP_LOCAL_VOLUME_CHANGED_EVT, &info, sizeof(info));
}

uint8_t app_bt_hfp_enable(uint8_t role, uint32_t feats)
{
    bt_hfp_enable_info_t info = {role, feats};
    return app_bt_submit(BT_OS_HFP_ENABLE_EVT, &info, sizeof(info));
}

uint8_t app_bt_hfp_connect(uint8_t conidx, uint8_t peer_role)
{
    bt_hfp_connect_info_t info = {conidx, peer_role};
    return app_bt_submit(BT_OS_HFP_CONNECT_EVT, &info, sizeof(info));
}

uint8_t app_bt_hfp_disconnect(uint8_t conidx)
{
    bt_hfp_call_start_info_t info = {conidx, 0};
    return app_bt_submit(BT_OS_HFP_DISCONNECT_EVT, &info, sizeof(info));
}

uint8_t app_bt_hfp_set_codec_type(uint8_t conidx, uint8_t codec_type)
{
    bt_hfp_set_codec_info_t info = {conidx, codec_type};
    return app_bt_submit(BT_OS_HFP_SET_CODEC_TYPE_EVT, &info, sizeof(info));
}

uint8_t app_bt_hfp_call_incoming(uint8_t conidx, uint8_t call_idx)
{
    bt_hfp_call_incomming_info_t info = {conidx, call_idx};
    return app_bt_submit(BT_OS_HFP_CALL_INCOMMING_EVT, &info, sizeof(info));
}

uint8_t app_bt_hfp_call_start(uint8_t conidx, uint8_t call_idx)
{
    bt_hfp_call_start_info_t info = {conidx, call_idx};
    return app_bt_submit(BT_OS_HFP_CALL_START_EVT, &info, sizeof(info));
}

uint8_t app_bt_hfp_call_accept(uint8_t conidx, uint8_t call_idx, uint8_t accept)
{
    bt_hfp_call_accept_info_t info = {conidx, call_idx, (uint8_t)(accept != 0)};
    return app_bt_submit(BT_OS_HFP_CALL_ACCEPT_EVT, &info, sizeof(info));
}

uint8_t app_bt_hfp_call_end(uint8_t conidx, uint8_t call_idx)
{
    bt_hfp_call_start_info_t info = {conidx, call_idx};
    return app_bt_submit(BT_OS_HFP_CALL_END_EVT, &info, sizeof(info));
}

uint8_t app_bt_hfp_call_add_audio(uint8_t conidx, uint8_t codec_type)
{
    bt_hfp_call_add_audio_info_t info = {conidx, codec_type};
    return app_bt_submit(BT_OS_HFP_CALL_ADD_AUDIO_EVT, &info, sizeof(info));
}

uint8_t app_bt_hfp_call_remove_audio(uint8_t conidx, uint8_t reason)
{
    bt_hfp_call_remove_audio_info_t info = {conidx, reason};
    return app_bt_submit(BT_OS_HFP_CALL_REMOVE_AUDIO_EVT, &info, sizeof(info));
}

static uint8_t app_bt_hfp_value_submit(uint16_t msg_id, uint8_t conidx, uint8_t value)
{
    bt_hfp_value_info_t info = {conidx, value};
    return app_bt_submit(msg_id, &info, sizeof(info));
}

uint8_t app_bt_hfp_set_bvra(uint8_t conidx, uint8_t vr)
{
    return app_bt_hfp_value_submit(BT_OS_HFP_SET_BVRA_EVT, conidx, vr);
}

uint8_t app_bt_hfp_send_dtmf(uint8_t conidx, uint8_t code)
{
    return app_bt_hfp_value_submit(BT_OS_HFP_SEND_DTMF_EVT, conidx, code);
}

uint8_t app_bt_hfp_set_btrh(uint8_t conidx, uint8_t value)
{
    return app_bt_hfp_value_submit(BT_OS_HFP_SET_BTRH_EVT, conidx, value);
}

uint8_t app_bt_hfp_set_chld(uint8_t conidx, uint8_t value)
{
    return app_bt_hfp_value_submit(BT_OS_HFP_SET_CHLD_EVT, conidx, value);
}

uint8_t app_bt_hfp_set_nrec(uint8_t conidx, uint8_t value)
{
    return app_bt_hfp_value_submit(BT_OS_HFP_SET_NREC_EVT, conidx, value);
}

uint8_t app_bt_hfp_set_speaker_gain(uint8_t conidx, uint8_t gain)
{
    return app_bt_hfp_value_submit(BT_OS_HFP_SET_SPEAKER_GAIN_EVT, conidx, gain);
}

uint8_t app_bt_hfp_get_status(uint8_t conidx, uint8_t status_type)
{
    return app_bt_hfp_value_submit(BT_OS_HFP_GET_STATUS_EVT, conidx, status_type);
}

uint8_t app_bt_hfp_set_status(uint8_t conidx, uint8_t status_type, uint16_t value)
{
    bt_hfp_status_info_t info = {conidx, status_type, value};
    return app_bt_submit(BT_OS_HFP_SET_STATUS_EVT, &info, sizeof(info));
}

static uint8_t app_bt_hfp_data_submit(uint16_t msg_id, uint8_t conidx, uint8_t type,
                                      uint16_t len, const uint8_t *data)
{
    uint16_t size;
    bt_hfp_data_info_t *info;
    uint8_t status;
    if((len != 0 && data == NULL) ||
       len > UINT16_MAX - sizeof(bt_hfp_data_info_t))
    {
        return 0;
    }
    size = (uint16_t)(sizeof(bt_hfp_data_info_t) + len);
    info = btos_malloc(size);
    if(info == NULL)
    {
        return 0;
    }
    info->conidx = conidx;
    info->type = type;
    info->len = len;
    if(len != 0)
    {
        memcpy(info->data, data, len);
    }
    status = app_bt_submit(msg_id, info, size);
    btos_free(info);
    return status;
}

uint8_t app_bt_hfp_set_vr_text(uint8_t conidx, uint8_t type, uint16_t len, const uint8_t *data)
{
    return app_bt_hfp_data_submit(BT_OS_HFP_SET_VR_TEXT_EVT, conidx, type, len, data);
}

uint8_t app_bt_hfp_set_num(uint8_t conidx, uint8_t call_idx, uint16_t len, const uint8_t *data)
{
    return app_bt_hfp_data_submit(BT_OS_HFP_SET_NUM_EVT, conidx, call_idx, len, data);
}

uint8_t app_bt_hfp_send_raw_data(uint8_t conidx, uint16_t len, const uint8_t *data)
{
    return app_bt_hfp_data_submit(BT_OS_HFP_SEND_RAW_DATA_EVT, conidx, 0, len, data);
}
#endif
#if (BLE_HOST_PRESENT) && !defined(WCN_TYPE_BT_SINGLE) && !defined(MFG_RAM_TEST)
uint8_t app_ble_adv_start(uint8_t adv_id, uint8_t adv_type)
{
    uint8_t status = 0;

    btos_event_t ev;
    ble_adv_info_t *adv_info;
    uint16_t ev_len = sizeof(btos_msg_t) + sizeof(ble_adv_info_t);

    ev.msg_body = btos_malloc(ev_len);
    if(ev.msg_body == NULL)
    {
        return 0;
    }
    memset(ev.msg_body, 0, ev_len);
    ev.msg_body->msg_id = BT_OS_ADV_START_EVT;
    ev.msg_body->param_len = ev_len;

    adv_info = (ble_adv_info_t *)ev.msg_body->param;
    adv_info->adv_id = adv_id;
    adv_info->adv_type = adv_type;

    //CLOGD("adv start:%d", voice_cnt_s++);

    status = app_bt_send_event(&ev);
    return status;
}

uint8_t app_ble_adv_stop(uint8_t adv_id)
{
    btos_event_t ev;
    ble_adv_info_t *adv_info;
    uint16_t ev_len = sizeof(btos_msg_t) + sizeof(ble_adv_info_t);

    ev.msg_body = btos_malloc(ev_len);
    if(ev.msg_body == NULL)
    {
        return 0;
    }
    memset(ev.msg_body, 0, ev_len);
    ev.msg_body->msg_id = BT_OS_ADV_STOP_EVT;
    ev.msg_body->param_len = ev_len;

    adv_info = (ble_adv_info_t *)ev.msg_body->param;
    adv_info->adv_id = adv_id;
    adv_info->adv_type = 0;

    //CLOGD("adv start:%d", voice_cnt_s++);

    return app_bt_send_event(&ev);
}

uint8_t app_ble_scan_start(uint8_t scan_id)
{
    uint8_t status = 0;

    btos_event_t ev;
    ble_scan_info_t *scan_info;
    uint16_t ev_len = sizeof(btos_msg_t) + sizeof(ble_scan_info_t);

    ev.msg_body = btos_malloc(ev_len);
    if(ev.msg_body == NULL)
    {
        return 0;
    }
    memset(ev.msg_body, 0, ev_len);
    ev.msg_body->msg_id = BT_OS_SCAN_START_EVT;
    ev.msg_body->param_len = ev_len;

    scan_info = (ble_scan_info_t *)ev.msg_body->param;
    scan_info->scan_id = scan_id;
    scan_info->scan_param_dft = 1;

    //CLOGD("adv start:%d", voice_cnt_s++);

    status = app_bt_send_event(&ev);
    return status;
}

uint8_t app_ble_scan_param(uint8_t type, uint8_t phy, uint16_t scan_intv, uint16_t scan_win)
{
    uint8_t status = 0;

    btos_event_t ev;
    ble_scan_info_t *scan_info;
    uint16_t ev_len = sizeof(btos_msg_t) + sizeof(ble_scan_info_t);

    ev.msg_body = btos_malloc(ev_len);
    if(ev.msg_body == NULL)
    {
        return 0;
    }
    memset(ev.msg_body, 0, ev_len);
    ev.msg_body->msg_id = BT_OS_SCAN_START_EVT;
    ev.msg_body->param_len = ev_len;

    scan_info = (ble_scan_info_t *)ev.msg_body->param;
    scan_info->scan_param_dft = 0;
    scan_info->scan_type = type;
    scan_info->scan_phy  = phy;
    scan_info->scan_intv = scan_intv;
    scan_info->scan_win  = scan_win;

    //CLOGD("adv start:%d", voice_cnt_s++);

    status = app_bt_send_event(&ev);
    return status;
}


uint8_t app_ble_scan_stop(uint8_t scan_id)
{
    uint8_t status = 0;

    btos_event_t ev;
    ble_scan_info_t *scan_info;
    uint16_t ev_len = sizeof(btos_msg_t) + sizeof(ble_scan_info_t);

    ev.msg_body = btos_malloc(ev_len);
    if(ev.msg_body == NULL)
    {
        return 0;
    }
    memset(ev.msg_body, 0, ev_len);
    ev.msg_body->msg_id = BT_OS_SCAN_STOP_EVT;
    ev.msg_body->param_len = ev_len;

    scan_info = (ble_scan_info_t *)ev.msg_body->param;
    scan_info->scan_id = scan_id;

    //CLOGD("adv start:%d", voice_cnt_s++);

    status = app_bt_send_event(&ev);
    return status;

}


uint8_t app_ble_conn(gap_bdaddr_t addr, uint8_t phy, uint16_t conn_intv_min, uint16_t conn_intv_max, uint16_t conn_latency, uint16_t conn_super_to)
{

    uint8_t status;

    btos_event_t ev;
    ble_conn_info_t *conn_info;
    uint16_t ev_len = sizeof(btos_msg_t) + sizeof(ble_conn_info_t);

    ev.msg_body = btos_malloc(ev_len);
    if(ev.msg_body == NULL)
    {
        return 0;
    }
    memset(ev.msg_body, 0, ev_len);
    ev.msg_body->msg_id = BT_OS_CONNECT_EVT;
    ev.msg_body->param_len = ev_len;

    conn_info = (ble_conn_info_t *)ev.msg_body->param;
    conn_info->addr = addr;
    conn_info->phy  = phy;
    conn_info->conn_intv_min = conn_intv_min;
    conn_info->conn_intv_max = conn_intv_max;
    conn_info->conn_latency = conn_latency;
    conn_info->conn_super_to = conn_super_to;

    //CLOGD("app hid s,idx:%d, len:%d", report_idx, length);

    status = app_bt_send_event(&ev);
    return status;

}


// disconnect / conn_update are role-agnostic (used by BT as well), keep them compiled.
uint8_t app_ble_disconnect(uint8_t conidx, uint8_t reason)
{

    uint8_t status;

    btos_event_t ev;
    ble_disconn_info_t *disconn_info;
    uint16_t ev_len = sizeof(btos_msg_t) + sizeof(ble_disconn_info_t);

    ev.msg_body = btos_malloc(ev_len);
    if(ev.msg_body == NULL)
    {
        return 0;
    }
    memset(ev.msg_body, 0, ev_len);
    ev.msg_body->msg_id = BT_OS_DISCONNECT_EVT;
    ev.msg_body->param_len = ev_len;

    disconn_info = (ble_disconn_info_t *)ev.msg_body->param;
    disconn_info->conidx = conidx;
    disconn_info->reason = reason;

    //CLOGD("app hid s,idx:%d, len:%d", report_idx, length);

    status = app_bt_send_event(&ev);
    return status;


}

uint8_t app_ble_conn_update(uint8_t conidx, uint16_t conn_intv_min, uint16_t conn_intv_max, uint16_t latency, uint16_t super_to)
{

    uint8_t status;

    btos_event_t ev;
    ble_conn_update_info_t *conn_update_info;
    uint16_t ev_len = sizeof(btos_msg_t) + sizeof(ble_conn_update_info_t);

    ev.msg_body = btos_malloc(ev_len);
    if(ev.msg_body == NULL)
    {
        return 0;
    }
    memset(ev.msg_body, 0, ev_len);
    ev.msg_body->msg_id = BT_OS_CONNECT_UPDATE_EVT;
    ev.msg_body->param_len = ev_len;

    conn_update_info = (ble_conn_update_info_t *)ev.msg_body->param;
    conn_update_info->conhdl = conidx;
    conn_update_info->intv_min = conn_intv_min;
    conn_update_info->intv_max = conn_intv_max;
    conn_update_info->latency = latency;
    conn_update_info->time_out = super_to;
    //CLOGD("app hid s,idx:%d, len:%d", report_idx, length);

    status = app_bt_send_event(&ev);
    return status;
}


uint8_t app_ble_hogpd_hid_send(uint8_t conidx, uint8_t report_idx, uint8_t length, uint8_t* value)
{
    if(length == 0 || value == NULL)
    {
        return 0;
    }

    uint8_t status;

    btos_event_t ev;
    ble_hogpd_info_t *hogpd_info;
    uint16_t ev_len = sizeof(btos_msg_t) + sizeof(ble_hogpd_info_t) + length;

    ev.msg_body = btos_malloc(ev_len);
    if(ev.msg_body == NULL)
    {
        return 0;
    }
    memset(ev.msg_body, 0, ev_len);
    ev.msg_body->msg_id = BT_OS_HID_SEND_EVT;
    ev.msg_body->param_len = ev_len;

    hogpd_info = (ble_hogpd_info_t *)ev.msg_body->param;
    hogpd_info->conidx = conidx;
    hogpd_info->report_idx = report_idx;
    hogpd_info->len = length;
    memcpy(hogpd_info->value, value, length);

    //CLOGD("app hid s,idx:%d, len:%d", report_idx, length);

    status = app_bt_send_event(&ev);
    return status;
}

//uint16_t voice_cnt_s = 0;
//uint16_t voice_cnt_r = 0;
//uint16_t voice_cnt_r_c = 0;

uint8_t app_ble_voice_data_send(uint8_t conidx, uint8_t report_idx, uint8_t length, uint8_t* value)
{
    if(length != 60 || value == NULL)
    {
        return 0;
    }

    btos_event_t ev;
    ble_hogpd_info_t *hogpd_info;
    uint16_t ev_len = sizeof(btos_msg_t) + sizeof(ble_hogpd_info_t) + length;
    uint8_t status = 0;
    ev.msg_body = btos_malloc(ev_len);
    if(ev.msg_body == NULL)
    {
        CLOGD("ev.msg_body null!");
        return status;
    }
    ev.msg_body->msg_id = BT_OS_VOICE_DATA_SEND_EVT;
    ev.msg_body->param_len = ev_len;

    hogpd_info = (ble_hogpd_info_t *)ev.msg_body->param;
    hogpd_info->conidx = conidx;
    hogpd_info->report_idx = report_idx;
    hogpd_info->len = length;
    memcpy(hogpd_info->value, value, length);

    //CLOGD("voc s:%d", voice_cnt_s++);

    return app_bt_send_event(&ev);
}

uint8_t app_ble_connected_state(uint8_t conidx)
{
    bt_stack_if_env_tag_t *stack_env = bt_stack_if_get_env();
    return (stack_env->bt_ble_connected != 0 &&
            stack_env->bt_ble_conidx == conidx) ? 1 : 0;
}
#endif // (BLE_HOST_PRESENT) && !defined(WCN_TYPE_BT_SINGLE)

#if (BT_STACK_PRESENT)

uint8_t app_bt_get_peer_info(uint8_t conidx, uint8_t type)
{
    if(type != GAP_INFO_VERSION || conidx < BLE_CONNECTION_MAX ||
       conidx >= BLE_CONNECTION_MAX + MAX_NB_ACTIVE_ACL)
    {
        return 0;
    }
    btos_event_t event;
    event.msg_body = btos_malloc(sizeof(btos_msg_t) + sizeof(bt_peer_info_req_t));
    if(event.msg_body == NULL)
    {
        return 0;
    }
    event.msg_body->msg_id = BT_OS_BT_GET_PEER_INFO_EVT;
    event.msg_body->param_len = sizeof(btos_msg_t) + sizeof(bt_peer_info_req_t);
    bt_peer_info_req_t *info = (bt_peer_info_req_t *)event.msg_body->param;
    info->conidx = conidx;
    info->type = type;
    return app_bt_send_event(&event);
}

uint8_t app_bt_scan(uint8_t enable)
{
    uint8_t status = 0;

    btos_event_t ev;
    bt_scan_info_t *scan_info;
    uint16_t ev_len = sizeof(btos_msg_t) + sizeof(bt_scan_info_t);

    ev.msg_body = btos_malloc(ev_len);
    if(ev.msg_body == NULL)
    {
        return 0;
    }
    memset(ev.msg_body, 0, ev_len);
    ev.msg_body->msg_id = BT_OS_BT_SCAN_EVT;
    ev.msg_body->param_len = ev_len;

    scan_info = (bt_scan_info_t *)ev.msg_body->param;

    scan_info->scan_en = enable;

    //CLOGD("adv start:%d", voice_cnt_s++);

    status = app_bt_send_event(&ev);
    return status;
}

uint8_t app_bt_inq_start_ex(uint8_t disc_mode, uint8_t max_count, uint8_t inq_len)
{
    uint8_t status = 0;

    btos_event_t ev;
    bt_inquiry_info_t *inquiry_info;
    uint16_t ev_len = sizeof(btos_msg_t) + sizeof(bt_inquiry_info_t);

    ev.msg_body = btos_malloc(ev_len);
    if(ev.msg_body == NULL)
    {
        return 0;
    }
    memset(ev.msg_body, 0, ev_len);
    ev.msg_body->msg_id = BT_OS_BT_INQ_START_EVT;
    ev.msg_body->param_len = ev_len;

    inquiry_info = (bt_inquiry_info_t *)ev.msg_body->param;

    inquiry_info->disc_mode = disc_mode;
    inquiry_info->max_count = max_count;
    inquiry_info->inq_len = inq_len;

    //CLOGD("adv start:%d", voice_cnt_s++);

    status = app_bt_send_event(&ev);
    return status;
}

uint8_t app_bt_inq_start(uint8_t disc_mode, uint8_t max_count)
{
    return app_bt_inq_start_ex(disc_mode, max_count, 8);
}

uint8_t app_bt_inq_stop(void)
{
    uint8_t status = 0;

    btos_event_t ev;
    uint16_t ev_len = sizeof(btos_msg_t);

    ev.msg_body = btos_malloc(ev_len);
    if(ev.msg_body == NULL)
    {
        return 0;
    }
    memset(ev.msg_body, 0, ev_len);
    ev.msg_body->msg_id = BT_OS_BT_INQ_STOP_EVT;
    ev.msg_body->param_len = 0;


    status = app_bt_send_event(&ev);
    return status;
}

uint8_t app_bt_conn(gap_bdaddr_t addr, uint16_t type, uint16_t clk_off, uint8_t page_scan_rep_mode)
{
    uint8_t status = 0;

    btos_event_t ev;
    bt_connect_info_t *connect_info;
    uint16_t ev_len = sizeof(btos_msg_t) + sizeof(bt_connect_info_t);

    ev.msg_body = btos_malloc(ev_len);
    if(ev.msg_body == NULL)
    {
        return 0;
    }
    memset(ev.msg_body, 0, ev_len);
    ev.msg_body->msg_id = BT_OS_BT_CONNECT_EVT;
    ev.msg_body->param_len = ev_len;

    connect_info = (bt_connect_info_t *)ev.msg_body->param;

    connect_info->addr    = addr;
    connect_info->type    = type;
    connect_info->clk_off = clk_off;
    connect_info->page_scan_rep_mode = page_scan_rep_mode;

    //CLOGD("adv start:%d", voice_cnt_s++);

    status = app_bt_send_event(&ev);
    return status;

}

uint8_t app_bt_conn_cancel(void)
{
    uint8_t status = 0;

    btos_event_t ev;
    uint16_t ev_len = sizeof(btos_msg_t);

    ev.msg_body = btos_malloc(ev_len);
    if(ev.msg_body == NULL)
    {
        return 0;
    }
    memset(ev.msg_body, 0, ev_len);
    ev.msg_body->msg_id = BT_OS_BT_CONNECT_CANCEL_EVT;
    ev.msg_body->param_len = 0;

    status = app_bt_send_event(&ev);
    return status;
}

uint8_t app_bt_disconnect(uint8_t conidx, uint8_t reason)
{
    uint8_t status;

    btos_event_t ev;
    ble_disconn_info_t *disconn_info;
    uint16_t ev_len = sizeof(btos_msg_t) + sizeof(ble_disconn_info_t);

    ev.msg_body = btos_malloc(ev_len);
    if(ev.msg_body == NULL)
    {
        return 0;
    }
    memset(ev.msg_body, 0, ev_len);
    ev.msg_body->msg_id = BT_OS_BT_DISCONNECT_EVT;
    ev.msg_body->param_len = ev_len;

    disconn_info = (ble_disconn_info_t *)ev.msg_body->param;
    disconn_info->conidx = conidx;
    disconn_info->reason = reason;

    //CLOGD("app hid s,idx:%d, len:%d", report_idx, length);

    status = app_bt_send_event(&ev);
    return status;

}

#endif

uint8_t app_bt_set_task_priority(uint8_t core, btos_task_id task_id, btos_prio priority)
{
    /* See bt_app_api.h for parameter semantics. */
    if(core == 0)
    {
        /* local core: set directly */
        btos_task_handle handle;

        handle = btos_get_task_handle_by_id(task_id);
        if(handle == NULL)
        {
            return 1;
        }

        /* 0 restores the creation-time default priority */
        if(priority == 0)
        {
            priority = btos_get_default_priority(task_id);
        }

        if(priority >= configMAX_PRIORITIES)
        {
            return 1;
        }

        btos_priority_set(handle, priority);
        CLOGI("app_bt_set_task_priority: local core task_id=%d prio=%d -> actual=%d",
              task_id, priority, uxTaskPriorityGet(handle));
        return 0;
    }
    else
    {
        /* peer core: only CP(host) -> AP(controller) via the non-C2H mrpc */
#if BT_CFG_IPC_H2C_ENABLED
        uint8_t ret = (uint8_t)bt_set_task_priority_api(task_id, priority);
        CLOGI("app_bt_set_task_priority: peer(AP) core task_id=%d prio=%d ret=%d",
              task_id, priority, ret);
        return ret;
#else
        /* single-core has no peer; AP core has no path */
        CLOGI("app_bt_set_task_priority: peer core not supported on this build");
        return 1;
#endif
    }
}
