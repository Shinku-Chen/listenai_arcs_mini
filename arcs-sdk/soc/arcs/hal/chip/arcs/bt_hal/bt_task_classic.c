#include "bt_stack_cfg.h"
#include "bt_task_dispatch.h"
#include "bt_service.h"
#include "bt_classic_api.h"
#include "bt_app_api.h"
#include "bt_app_handlers.h"
#include "bt_classic_media_api.h"
#include "bt_classic_call_api.h"
#include "bt_a2dp.h"
#include "bt_avrcp.h"
#include "ble_gap.h"
#include "ble_plf_config.h"
#include "aud_common.h"

extern void app_bt_data_free(void *ptr);

#if BT_STACK_PRESENT
bt_task_event_result_t bt_task_classic_handle(const btos_event_t *event, uint8_t *msg_free)
{
    (void)msg_free;
    bt_task_event_result_t result = BT_TASK_EVENT_HANDLED;
    if (event == NULL || event->msg_body == NULL) {
        return BT_TASK_EVENT_NOT_HANDLED;
    }
    switch (event->msg_body->msg_id) {
    case BT_OS_BT_GET_PEER_INFO_EVT:
        app_bt_get_peer_info_handler((bt_peer_info_req_t *)event->msg_body->param);
        break;
    case BT_OS_BT_SCAN_EVT:
        bt_stack_bt_scan(((bt_scan_info_t *)event->msg_body->param)->scan_en);
        break;
    case BT_OS_BT_INQ_START_EVT: {
        bt_inquiry_info_t *info = (bt_inquiry_info_t *)event->msg_body->param;
        bt_stack_bt_inquiry_ex(info->disc_mode, info->max_count, info->inq_len);
        break;
    }
    case BT_OS_BT_INQ_STOP_EVT:
        bt_stack_bt_inquiry_stop();
        break;
    case BT_OS_BT_CONNECT_EVT: {
        bt_connect_info_t *info = (bt_connect_info_t *)event->msg_body->param;
        bt_stack_bt_connect(info->addr, info->type, info->clk_off, info->page_scan_rep_mode);
        break;
    }
    case BT_OS_BT_CONNECT_CANCEL_EVT:
        bt_stack_bt_connect_cancel();
        break;
    case BT_OS_BT_DISCONNECT_EVT: {
        ble_disconn_info_t *info = (ble_disconn_info_t *)event->msg_body->param;
        if (info->conidx >= BLE_CONNECTION_MAX &&
            info->conidx < BLE_CONNECTION_MAX + MAX_NB_ACTIVE_ACL) {
            bt_stack_bt_disconnect(info->conidx, info->reason);
            break;
        }
        CLOGW("classic disconnect invalid conidx:%u", info->conidx);
        result = BT_TASK_EVENT_NOT_HANDLED;
        break;
    }
    case BT_OS_DISCONNECT_EVT: {
        ble_disconn_info_t *info = (ble_disconn_info_t *)event->msg_body->param;
        if (info->conidx >= BLE_CONNECTION_MAX &&
            info->conidx < BLE_CONNECTION_MAX + MAX_NB_ACTIVE_ACL) {
            bt_stack_bt_disconnect(info->conidx, info->reason);
            break;
        }
        result = BT_TASK_EVENT_NOT_HANDLED;
        break;
    }
    case BT_OS_GAP_AUTH_REQ_EVT: {
        bt_gap_auth_req_info_t *info = (bt_gap_auth_req_info_t *)event->msg_body->param;
        bt_gap_auth_req(info->conidx, info->sec_req);
        break;
    }
    case BT_OS_GAP_SAVE_LK_EVT: {
        bt_gap_save_lk_info_t *info = (bt_gap_save_lk_info_t *)event->msg_body->param;
        bt_gap_save_lk_mem_to_nvs(info->conidx);
        break;
    }
#if BT_CALL_PRESENT
    case BT_OS_BT_SET_ASIC_CVSD_EVT:
        app_bt_set_asic_cvsd_en(((bt_set_asic_cvsd_info_t *)event->msg_body->param)->enable);
        break;
#endif
#if BT_MUSIC_PRESENT
    case BT_OS_A2DP_SEND_MEDIA_EVT: {
        bt_a2dp_send_media_info_t *i = (bt_a2dp_send_media_info_t *)event->msg_body->param;
        bt_stack_a2dp_send_media_handle(i->conidx, i->frame_num, i->len, i->data);
        break;
    }
    case BT_OS_A2DP_ENABLE_EVT: {
        bt_a2dp_enable_info_t *i = (bt_a2dp_enable_info_t *)event->msg_body->param;
        bt_a2dp_cfg_t cfg = { .a2dp_role = i->a2dp_role, .aac_support = i->aac_support };
        bt_stack_a2dp_enable(&cfg);
        break;
    }
    case BT_OS_A2DP_CONNECT_EVT: {
        bt_a2dp_connect_info_t *i = (bt_a2dp_connect_info_t *)event->msg_body->param;
        app_a2dp_connect(i->conidx, i->role);
        break;
    }
    case BT_OS_A2DP_START_EVT: {
        uint8_t conidx = ((bt_a2dp_start_info_t *)event->msg_body->param)->conidx;
        bt_stack_a2dp_exit_sniff(conidx);
        app_a2dp_start(conidx);
        break;
    }
    case BT_OS_A2DP_DISCONNECT_EVT:
        app_a2dp_disconnect(((bt_a2dp_start_info_t *)event->msg_body->param)->conidx);
        break;
    case BT_OS_A2DP_SUSPEND_EVT:
        app_a2dp_suspend(((bt_a2dp_start_info_t *)event->msg_body->param)->conidx);
        break;
    case BT_OS_A2DP_ABORT_EVT:
        app_a2dp_abort(((bt_a2dp_start_info_t *)event->msg_body->param)->conidx);
        break;
    case BT_OS_A2DP_CLOSE_EVT:
        app_a2dp_close(((bt_a2dp_start_info_t *)event->msg_body->param)->conidx);
        break;
    case BT_OS_A2DP_GET_CAPS_EVT:
        app_a2dp_get_media_caps(((bt_a2dp_caps_info_t *)event->msg_body->param)->role);
        break;
    case BT_OS_A2DP_SET_CAPS_EVT: {
        bt_a2dp_caps_info_t *i = (bt_a2dp_caps_info_t *)event->msg_body->param;
        app_a2dp_set_media_caps(i->role, &i->caps);
        break;
    }
    case BT_OS_AUD_A2DP_SEND_START_EVT: {
        bt_aud_a2dp_send_start_info_t *i = (bt_aud_a2dp_send_start_info_t *)event->msg_body->param;
        bt_stack_a2dp_send_start(i->conidx, i->codec, i->ch, i->sample_rate);
        break;
    }
    case BT_OS_AUD_A2DP_SEND_STOP_EVT: {
        bt_aud_a2dp_send_stop_info_t *i = (bt_aud_a2dp_send_stop_info_t *)event->msg_body->param;
        bt_stack_a2dp_send_stop(i->conidx, i->status);
        break;
    }
    case BT_OS_AUD_A2DP_SEND_DATA_EVT: {
        bt_aud_a2dp_send_data_info_t *i = (bt_aud_a2dp_send_data_info_t *)event->msg_body->param;
        bt_stack_a2dp_send_data(i->conidx, i->frame_num, i->seq, i->len, i->data);
        break;
    }
    case BT_OS_AVRCP_PLAY_STATUS_SET_EVT: {
        bt_avrcp_play_status_info_t *i = (bt_avrcp_play_status_info_t *)event->msg_body->param;
        app_avrcp_play_status_set(i->conidx, i->play_status);
        break;
    }
    case BT_OS_AVRCP_PRESS_EVT: {
        bt_avrcp_press_info_t *i = (bt_avrcp_press_info_t *)event->msg_body->param;
        app_avrcp_press_req(i->conidx, i->key_type, i->key_id, i->key_value);
        break;
    }
    case BT_OS_AVRCP_NOTIFY_EVT: {
        bt_avrcp_notify_info_t *i = (bt_avrcp_notify_info_t *)event->msg_body->param;
        app_avrcp_notify_req(i->conidx, i->event_id);
        break;
    }
    case BT_OS_AVRCP_META_EVT: {
        bt_avrcp_meta_info_t *i = (bt_avrcp_meta_info_t *)event->msg_body->param;
        app_avrcp_meta_req(i->conidx, i->info_id);
        break;
    }
    case BT_OS_AVRCP_SET_ABSOLUTE_VOLUME_EVT: {
        bt_avrcp_absolute_volume_info_t *i = (bt_avrcp_absolute_volume_info_t *)event->msg_body->param;
        app_avrcp_set_absolute_volume(i->conidx, i->volume & 0x7f);
        break;
    }
    case BT_OS_AVRCP_LOCAL_VOLUME_CHANGED_EVT: {
        bt_avrcp_absolute_volume_info_t *i = (bt_avrcp_absolute_volume_info_t *)event->msg_body->param;
        bt_stack_avrcp_local_volume_set(i->conidx, i->volume & 0x7f);
        break;
    }
#endif
#if BT_CALL_PRESENT
    case BT_OS_HFP_ENABLE_EVT: {
        bt_hfp_enable_info_t *i = (bt_hfp_enable_info_t *)event->msg_body->param;
        bt_hfp_cfg_t cfg = { .hfp_role = i->hfp_role, .hfp_feats = i->hfp_feats };
        bt_stack_hfp_enable(&cfg);
        break;
    }
    case BT_OS_HFP_CONNECT_EVT: {
        bt_hfp_connect_info_t *i = (bt_hfp_connect_info_t *)event->msg_body->param;
        app_hfp_connect(i->conidx, i->peer_role);
        break;
    }
    case BT_OS_HFP_SET_CODEC_TYPE_EVT: {
        bt_hfp_set_codec_info_t *i = (bt_hfp_set_codec_info_t *)event->msg_body->param;
        app_hfp_set_codec_type(i->conidx, i->codec_type);
        break;
    }
    case BT_OS_HFP_CALL_START_EVT: {
        bt_hfp_call_start_info_t *i = (bt_hfp_call_start_info_t *)event->msg_body->param;
        app_hfp_call_start(i->conidx, i->call_idx);
        break;
    }
    case BT_OS_HFP_DISCONNECT_EVT:
        app_hfp_disconnect(((bt_hfp_call_start_info_t *)event->msg_body->param)->conidx);
        break;
    case BT_OS_HFP_CALL_ACCEPT_EVT: {
        bt_hfp_call_accept_info_t *i = (bt_hfp_call_accept_info_t *)event->msg_body->param;
        app_hfp_call_accept(i->conidx, i->call_idx, i->accept);
        break;
    }
    case BT_OS_HFP_CALL_END_EVT: {
        bt_hfp_call_start_info_t *i = (bt_hfp_call_start_info_t *)event->msg_body->param;
        app_hfp_call_end(i->conidx, i->call_idx);
        break;
    }
    case BT_OS_HFP_SET_BVRA_EVT: {
        bt_hfp_value_info_t *i = (bt_hfp_value_info_t *)event->msg_body->param;
        app_hfp_set_bvra(i->conidx, i->value);
        break;
    }
    case BT_OS_HFP_SEND_DTMF_EVT: {
        bt_hfp_value_info_t *i = (bt_hfp_value_info_t *)event->msg_body->param;
        app_hfp_send_dtmf(i->conidx, i->value);
        break;
    }
    case BT_OS_HFP_SET_VR_TEXT_EVT:
    case BT_OS_HFP_SET_NUM_EVT: {
        bt_hfp_data_info_t *i = (bt_hfp_data_info_t *)event->msg_body->param;
        if (event->msg_body->param_len < sizeof(*i)) {
            CLOGW("hfp data payload short,id:%u len:%u", event->msg_body->msg_id,
                  event->msg_body->param_len);
            break;
        }
        if (i->len > UINT8_MAX ||
            i->len > event->msg_body->param_len - sizeof(*i)) {
            CLOGW("hfp data too long,id:%u len:%u", event->msg_body->msg_id, i->len);
            break;
        }
        if (event->msg_body->msg_id == BT_OS_HFP_SET_VR_TEXT_EVT) {
            app_hfp_set_vr_text(i->conidx, i->type, (uint8_t)i->len, i->data);
        } else {
            app_hfp_set_num(i->conidx, i->type, (uint8_t)i->len, i->data);
        }
        break;
    }
    case BT_OS_HFP_SET_BTRH_EVT: {
        bt_hfp_value_info_t *i = (bt_hfp_value_info_t *)event->msg_body->param;
        app_hfp_set_btrh(i->conidx, i->value);
        break;
    }
    case BT_OS_HFP_SET_CHLD_EVT: {
        bt_hfp_value_info_t *i = (bt_hfp_value_info_t *)event->msg_body->param;
        app_hfp_set_chld(i->conidx, i->value);
        break;
    }
    case BT_OS_HFP_SET_NREC_EVT: {
        bt_hfp_value_info_t *i = (bt_hfp_value_info_t *)event->msg_body->param;
        app_hfp_set_nrec(i->conidx, i->value);
        break;
    }
    case BT_OS_HFP_SET_SPEAKER_GAIN_EVT: {
        bt_hfp_value_info_t *i = (bt_hfp_value_info_t *)event->msg_body->param;
        app_hfp_set_speaker_gain(i->conidx, i->value);
        break;
    }
    case BT_OS_HFP_GET_STATUS_EVT: {
        bt_hfp_value_info_t *i = (bt_hfp_value_info_t *)event->msg_body->param;
        app_hfp_get_status(i->conidx, i->value);
        break;
    }
    case BT_OS_HFP_SET_STATUS_EVT: {
        bt_hfp_status_info_t *i = (bt_hfp_status_info_t *)event->msg_body->param;
        app_hfp_set_status(i->conidx, i->status_type, i->status_val);
        break;
    }
    case BT_OS_HFP_SEND_RAW_DATA_EVT: {
        bt_hfp_data_info_t *i = (bt_hfp_data_info_t *)event->msg_body->param;
        if (event->msg_body->param_len < sizeof(*i)) {
            CLOGW("hfp raw payload short:%u", event->msg_body->param_len);
            break;
        }
        if (i->len > event->msg_body->param_len - sizeof(*i)) {
            CLOGW("hfp raw data invalid len:%u", i->len);
            break;
        }
        app_hfp_send_raw_data(i->conidx, i->len, i->data);
        break;
    }
    case BT_OS_AUD_HFP_SEND_START_EVT: {
        bt_aud_hfp_send_start_info_t *i = (bt_aud_hfp_send_start_info_t *)event->msg_body->param;
        bt_stack_hfp_send_start(i->conidx, i->codec_type);
        break;
    }
    case BT_OS_AUD_HFP_SEND_STOP_EVT: {
        bt_aud_hfp_send_stop_info_t *i = (bt_aud_hfp_send_stop_info_t *)event->msg_body->param;
        bt_stack_hfp_send_stop(i->conidx, i->reason);
        break;
    }
    case BT_OS_AUD_HFP_SEND_DATA_EVT: {
        bt_aud_hfp_send_data_info_t *i = (bt_aud_hfp_send_data_info_t *)event->msg_body->param;
        bt_stack_hfp_send_data(i->conidx, i->pkt_sta, i->len, i->data);
        break;
    }
    case BT_OS_HFP_CALL_ADD_AUDIO_EVT: {
        bt_hfp_call_add_audio_info_t *i = (bt_hfp_call_add_audio_info_t *)event->msg_body->param;
        bt_stack_hfp_call_add_audio(i->conidx, i->codec_type);
        break;
    }
    case BT_OS_HFP_CALL_REMOVE_AUDIO_EVT: {
        bt_hfp_call_remove_audio_info_t *i = (bt_hfp_call_remove_audio_info_t *)event->msg_body->param;
        bt_stack_hfp_call_remove_audio(i->conidx, i->reason);
        break;
    }
    case BT_OS_HFP_CALL_INCOMMING_EVT: {
        bt_hfp_call_incomming_info_t *i = (bt_hfp_call_incomming_info_t *)event->msg_body->param;
        app_hfp_call_incomming(i->conidx, i->idx);
        break;
    }
    case BT_OS_HFP_SEND_AUD_EVT: {
        bt_hfp_send_aud_info_t *i = (bt_hfp_send_aud_info_t *)event->msg_body->param;
        bt_stack_hfp_send_media_handle(i->conidx, i->len, i->data);
        break;
    }
#endif
    case BT_OS_DATA_SEND_CNF_EVT:
        app_bt_data_free(((bt_aud_pkt_info_t *)event->msg_body->param)->data);
        break;
    default:
        result = BT_TASK_EVENT_NOT_HANDLED;
        break;
    }
    return result;
}
#endif
