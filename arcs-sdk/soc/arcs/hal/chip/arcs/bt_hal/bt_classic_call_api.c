/*
 * bt_classic_call_api.c - Classic call (HFP/SCO) API implementation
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
#include "aud_common.h"

#include "bt_stack_cfg.h"
#include "bt_service.h"
#include "bt_classic_call_api.h"
#include "btos_al.h"
#include "bt_app_api.h"
#include "bt_os_task.h"
#include "aud_os_task.h"

#if (BT_STACK_PRESENT && BT_CALL_PRESENT)
#include "bt_hfp.h"

/*
 * LOCAL FUNCTIONS DECLARATION
 ****************************************************************************************
 */

static void hfp_enable_cmp(uint16_t status);
static void hfp_disable_cmp(uint16_t status);
static void hfp_receive_media_from_peer(uint8_t conidx, uint8_t pkt_sta, uint16_t len, uint8_t *data);
static void hfp_send_media_cmp(uint8_t conidx, uint8_t status, uint8_t *data);

uint8_t bt_stack_hfp_send_start(uint8_t conidx, uint8_t codec);
void bt_stack_hfp_send_stop(uint8_t conidx, uint8_t status);
void bt_stack_hfp_send_data(uint8_t conidx, uint8_t pkt_sta, uint16_t len, uint8_t *data);

/*
 * LOCAL VARIABLES
 ****************************************************************************************
 */

extern const bt_hfp_cb_t bt_hfp_cb;
extern void app_bt_data_free(void *ptr);

static bool s_hfp_tx_full;
static uint32_t s_hfp_tx_submit_fail_count;
static uint32_t s_hfp_tx_error_count;

/*
 * GLOBAL VARIABLES
 ****************************************************************************************
 */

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

uint8_t hfp_aud_type_switch(uint8_t bt_codec)
{
    uint8_t aud_type = AUD_TYPE_NONE;
    switch(bt_codec)
    {
        case HFP_MEDIA_CODEC_AUTO :
        case HFP_MEDIA_CODEC_CVSD :
        case HFP_MEDIA_CODEC_SCO :
            aud_type = AUD_TYPE_CVSD;
            break;
        case HFP_MEDIA_CODEC_MSBC : 
            aud_type = AUD_TYPE_MSBC;
            break;
        default : 
            aud_type = AUD_TYPE_NONE;
            break;
    }
    return aud_type;
}

void bt_stack_hfp_enable(bt_hfp_cfg_t *cfg)
{
    CLOGD("hfp en, role:%d,feats:0x%x", cfg->hfp_role, cfg->hfp_feats);
    app_hfp_enable(cfg->hfp_role, cfg->hfp_feats, &bt_hfp_cb);
}

void bt_stack_hfp_disable(void)
{
    CLOGD("hfp dis");
    app_hfp_disable();
}

static bool bt_stack_hfp_tx_acquire(void)
{
    bt_stack_if_env_tag_t *stack_env = bt_stack_if_get_env();
    uint32_t protect = btos_protect();

    if(stack_env->bt_call_tx_pending >= BT_STACK_HFP_TX_PENDING_MAX)
    {
        s_hfp_tx_full = true;
        btos_unprotect(protect);
        return false;
    }
    stack_env->bt_call_tx_pending++;
    btos_unprotect(protect);
    return true;
}

bool bt_stack_hfp_send_media_to_peer(uint8_t conidx, uint16_t len, uint8_t *data)
{
    bt_stack_if_env_tag_t *stack_env = bt_stack_if_get_env();
    btos_event_t ev;
    bt_hfp_send_aud_info_t *info;
    uint32_t protect;

    if((data == NULL) || (len == 0))
    {
        return false;
    }
    ev.msg_body = btos_malloc(sizeof(btos_msg_t) + sizeof(*info));
    if(ev.msg_body == NULL)
    {
        return false;
    }
    if(!bt_stack_hfp_tx_acquire())
    {
        btos_free(ev.msg_body);
        return false;
    }
    ev.msg_body->msg_id = BT_OS_HFP_SEND_AUD_EVT;
    ev.msg_body->param_len = sizeof(*info);
    info = (bt_hfp_send_aud_info_t *)ev.msg_body->param;
    info->conidx = conidx;
    info->len = len;
    info->data = data;
    if(btos_send_event(OS_TASK_ID_BT, &ev, BTOS_TASK_NO_DELAY) != pdTRUE)
    {
        /* Cancel the local reservation without changing stack TX statistics. */
        protect = btos_protect();
        if(stack_env->bt_call_tx_pending > 0)
        {
            stack_env->bt_call_tx_pending--;
        }
        if(stack_env->bt_call_tx_pending < BT_STACK_HFP_TX_PENDING_MAX)
        {
            s_hfp_tx_full = false;
        }
        btos_unprotect(protect);
        btos_free(ev.msg_body);
        return false;
    }
    return true;
}

void bt_stack_hfp_send_media_handle(uint8_t conidx, uint16_t len, uint8_t *data)
{
    bt_stack_if_env_tag_t *stack_env = bt_stack_if_get_env();
    uint32_t protect;
    int submit_status;

    if(stack_env->bt_open != BT_STATE_OPENED)
    {
        bt_hfp_cb.cb_hfp_send_media_cmp(conidx, BT_GAP_ERR_COMMAND_DISALLOWED, data);
        return;
    }
    submit_status = app_hfp_send_aud_to_peer(conidx, len, data);
    if(submit_status != 0)
    {
        uint32_t submit_fail_count;

        /* No stack completion follows a synchronous submit failure. */
        bt_hfp_cb.cb_hfp_send_media_cmp(conidx, (uint8_t)submit_status, data);
        protect = btos_protect();
        submit_fail_count = ++s_hfp_tx_submit_fail_count;
        btos_unprotect(protect);
        if((submit_fail_count == 1) || ((submit_fail_count % 256) == 0))
        {
            CLOGI("hfp tx submit failed,c:%u,len:%u,sta:0x%x,count:%u",
                  conidx, len, submit_status, submit_fail_count);
        }
        return;
    }
    protect = btos_protect();
    s_hfp_tx_submit_fail_count = 0;
    btos_unprotect(protect);
}

void bt_stack_hfp_send_media_complete(uint8_t conidx, uint8_t status, uint8_t *data)
{
    bt_stack_if_env_tag_t *stack_env = bt_stack_if_get_env();
    bool report_error = false;
    uint16_t tx_pending;
    uint32_t error_count = 0;
    uint32_t protect = btos_protect();

    if(stack_env->bt_call_tx_pending > 0)
    {
        stack_env->bt_call_tx_pending--;
    }
    if(stack_env->bt_call_tx_pending < BT_STACK_HFP_TX_PENDING_MAX)
    {
        s_hfp_tx_full = false;
    }
    if(status != 0)
    {
        s_hfp_tx_error_count++;
        error_count = s_hfp_tx_error_count;
        report_error = (error_count == 1) || ((error_count % 256) == 0);
    }
    else
    {
        s_hfp_tx_error_count = 0;
    }
    tx_pending = stack_env->bt_call_tx_pending;
    btos_unprotect(protect);

    if(report_error)
    {
        CLOGI("hfp call rsp,c:%u,data:%p,sta:0x%x,pending:%u,err:%u",
              conidx, (void *)data, status, tx_pending, error_count);
    }
}

void bt_stack_hfp_tx_pending_reset(void)
{
    bt_stack_if_env_tag_t *stack_env = bt_stack_if_get_env();
    uint32_t protect = btos_protect();

    stack_env->bt_call_tx_pending = 0;
    s_hfp_tx_full = false;
    s_hfp_tx_submit_fail_count = 0;
    s_hfp_tx_error_count = 0;
    btos_unprotect(protect);
}

uint16_t bt_stack_hfp_tx_pending_get(void)
{
    bt_stack_if_env_tag_t *stack_env = bt_stack_if_get_env();
    uint16_t tx_pending;
    uint32_t protect = btos_protect();

    tx_pending = stack_env->bt_call_tx_pending;
    btos_unprotect(protect);
    return tx_pending;
}

void bt_stack_hfp_send_data(uint8_t conidx, uint8_t pkt_sta, uint16_t len, uint8_t *data)
{
    btos_event_t ev;
    bt_call_pkt_info_t *pkt_info;
    uint16_t ev_len = sizeof(btos_msg_t) + sizeof(bt_call_pkt_info_t);
    
    ev.msg_body = btos_malloc(ev_len);
    if(ev.msg_body == NULL)
    {
        CLOGE("hfp audio event alloc failed,len:%u", len);
        app_bt_data_free(data);
        return;
    }
    ev.msg_body->msg_id = AUD_OS_RCV_DATA_EVT;
    ev.msg_body->param_len = sizeof(bt_call_pkt_info_t);
    
    pkt_info = (bt_call_pkt_info_t *)ev.msg_body->param;
    pkt_info->conidx = conidx;
    pkt_info->pkt_sta = pkt_sta;
    pkt_info->len = len;
    pkt_info->data = data;

    if(!btos_send_event(OS_TASK_ID_AUD, &ev, BTOS_TASK_MAX_DELAY))
    {
        CLOGE("hfp audio event enqueue failed,len:%u", len);
        app_bt_data_free(data);
        btos_free(ev.msg_body);
    }
}

uint8_t bt_stack_hfp_send_start(uint8_t conidx, uint8_t codec)
{
    btos_event_t ev;
    aud_codec_info_t *aud_info;

    ev.msg_body = btos_malloc(sizeof(btos_msg_t) + sizeof(aud_codec_info_t));
    if(ev.msg_body == NULL)
    {
        return 0xff;
    }
    ev.msg_body->msg_id = AUD_OS_START_EVT;
    ev.msg_body->param_len = sizeof(aud_codec_info_t);

    aud_info = (aud_codec_info_t *)ev.msg_body->param;
    memset(aud_info, 0, sizeof(*aud_info));
    aud_info->conidx = conidx;
    aud_info->aud_type = hfp_aud_type_switch(codec);
    aud_info->aud_ch = 1;
    aud_info->aud_bits_wide = 16;
    aud_info->frame_dur = 75;
    if(aud_info->aud_type == AUD_TYPE_NONE)
    {
        btos_free(ev.msg_body);
        return 0xff;
    }
    aud_info->frame_len = (aud_info->aud_type == AUD_TYPE_MSBC) ? 60 : 120;
    aud_info->aud_sample = (aud_info->aud_type == AUD_TYPE_CVSD) ? 8000 : 16000;

    CLOGI("hfp audio cfg,c:%u,codec:%u,type:%u,sample:%u,frame:%u",
          conidx, codec, aud_info->aud_type, aud_info->aud_sample,
          aud_info->frame_len);

    return btos_send_event(OS_TASK_ID_AUD, &ev, BTOS_TASK_MAX_DELAY);
}

void bt_stack_hfp_send_stop(uint8_t conidx, uint8_t status)
{
    btos_event_t ev;

    ev.msg_body = btos_malloc(sizeof(btos_msg_t) + 2);
    if(ev.msg_body == NULL)
    {
        CLOGE("hfp stop event alloc failed");
        return;
    }
    ev.msg_body->msg_id = AUD_OS_STOP_EVT;
    ev.msg_body->param_len = 2;
    *ev.msg_body->param = conidx;
    *(ev.msg_body->param + 1) = status;
    btos_send_event(OS_TASK_ID_AUD, &ev, BTOS_TASK_MAX_DELAY);
}

void bt_stack_hfp_local_ring(uint8_t enable)
{
    btos_event_t ev;

    ev.msg_body = btos_malloc(sizeof(btos_msg_t) + 1);
    if(ev.msg_body == NULL)
    {
        CLOGE("hfp ring event alloc failed");
        return;
    }
    ev.msg_body->msg_id = AUD_OS_HFP_RING_EVT;
    ev.msg_body->param_len = 1;
    ev.msg_body->param[0] = (enable != 0);
    btos_send_event(OS_TASK_ID_AUD, &ev, BTOS_TASK_MAX_DELAY);
}

void bt_stack_hfp_volume_apply(uint8_t conidx, uint8_t volume)
{
#if (BT_STACK_CLASSIC_ROLE == BT_STACK_CLASSIC_SINK)
    bt_stack_if_env_tag_t *stack_env = bt_stack_if_get_env();
    btos_event_t ev;

    if((volume > 15) ||
       (conidx != stack_env->bt_classic_conidx) ||
       (stack_env->bt_classic_hfp_connected != 1))
    {
        return;
    }

    ev.msg_body = btos_malloc(sizeof(btos_msg_t) + 1);
    if(ev.msg_body == NULL)
    {
        CLOGE("hfp volume event alloc failed");
        return;
    }

    ev.msg_body->msg_id = AUD_OS_HFP_VOLUME_EVT;
    ev.msg_body->param_len = 1;
    ev.msg_body->param[0] = volume;
    btos_send_event(OS_TASK_ID_AUD, &ev, BTOS_TASK_MAX_DELAY);
#else
    (void)conidx;
    (void)volume;
#endif
}

bool bt_stack_hfp_call_add_audio(uint8_t conidx, uint8_t codec_type)
{
    bt_stack_if_env_tag_t *stack_env = bt_stack_if_get_env();

    CLOGD("hfp add audio, conidx:%d, codec:%d, sco state:%d", conidx, codec_type, stack_env->bt_call_sco_state);
    if(stack_env->bt_call_sco_state != BT_CALL_SCO_STATE_IDLE)
    {
        CLOGD("hfp add audio ignored, sco state:%d", stack_env->bt_call_sco_state);
        return false;
    }

    stack_env->bt_call_sco_state = BT_CALL_SCO_STATE_OPENING;
    app_hfp_call_add_audio(conidx, codec_type);
    return true;
}

bool bt_stack_hfp_call_remove_audio(uint8_t conidx, uint8_t reason)
{
    bt_stack_if_env_tag_t *stack_env = bt_stack_if_get_env();

    CLOGD("hfp remove audio, conidx:%d, reason:0x%x, sco state:%d", conidx, reason, stack_env->bt_call_sco_state);

    if(stack_env->bt_call_sco_state == BT_CALL_SCO_STATE_IDLE)
    {
        CLOGD("hfp remove audio ignored, sco state:%d", stack_env->bt_call_sco_state);
        return false;
    }

    stack_env->bt_call_sco_state = BT_CALL_SCO_STATE_IDLE;
    app_hfp_call_remove_audio(conidx, reason);
    return true;
}

/**
 * @brief HFP connect state update
 * @param conidx 
 * @param connected true-connected?false-disconnected
 */
void bt_stack_hfp_connection_update(uint8_t conidx, bool connected)
{
    btos_event_t ev;
    
    ev.msg_body = btos_malloc(sizeof(btos_msg_t) + 1);
    if(ev.msg_body == NULL)
    {
        CLOGE("hfp connection event alloc failed");
        return;
    }
    ev.msg_body->msg_id = AUD_OS_HFP_CONNECTION_UPDATE_EVT;
    ev.msg_body->param_len = 1;
    
    // conidx (0xFF disconnect)
    *ev.msg_body->param = connected ? conidx : 0xFF;
    
    btos_send_event(OS_TASK_ID_AUD, &ev, BTOS_TASK_MAX_DELAY);
    
    CLOGD("HFP connection event sent: conidx=%d, connected=%d", conidx, connected);
}

#endif
