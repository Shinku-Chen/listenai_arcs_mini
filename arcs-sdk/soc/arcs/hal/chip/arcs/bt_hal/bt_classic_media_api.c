/*
 * bt_classic_media_api.c - Classic media (A2DP/AVRCP) API implementation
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
#include "ble_lea.h"
#include "aud_common.h"

#include "bt_stack_cfg.h"
#include "bt_service.h"
#include "bt_classic_media_api.h"
#include "btos_al.h"
#include "bt_app_api.h"
#include "bt_os_task.h"
#include "aud_os_task.h"

#if (BT_STACK_PRESENT && BT_MUSIC_PRESENT)
#include "bt_a2dp.h"
#include "bt_avrcp.h"
/*
 * LOCAL FUNCTIONS DECLARATION
 ****************************************************************************************
 */

static void a2dp_enable_cmp(uint16_t status);
static void a2dp_revoke_cmp(uint16_t status);
static void a2dp_start_ind(uint8_t conidx, uint8_t codec, uint8_t ch, uint16_t sample_rate);
static void a2dp_stop_ind(uint8_t conidx, uint8_t status);
static void a2dp_media_ind(uint8_t conidx, uint8_t frame_num, uint16_t seq, uint16_t len, uint8_t *data);
static void avrcp_connect_cmp(uint16_t status);
static void avrcp_disconnect_cmp(uint16_t status);
static void avrcp_avrcp_press_cmp(uint16_t status);
static void avrcp_notify_cmp(uint16_t status);
static void avrcp_media_cmp(uint16_t status);
/*
 * LOCAL VARIABLES
 ****************************************************************************************
 */
extern const bt_a2dp_cb_t bt_a2dp_cb;

extern const bt_avrcp_cb_t bt_avrcp_cb;
extern void app_bt_data_free(void *ptr);
/*
 * GLOBAL VARIABLES
 ****************************************************************************************
 */
extern struct ble_rf_api lsip_rf;

static uint32_t s_a2dp_tx_error_count;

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

uint8_t a2dp_aud_type_switch(uint8_t bt_codec)
{
    uint8_t aud_type = AUD_TYPE_NONE;
    switch(bt_codec)
    {
        case A2DP_MEDIA_CODEC_SBC : 
            aud_type = AUD_TYPE_SBC;
            break;
        case A2DP_MEDIA_CODEC_MPEG1_2_AUDIO : 
            aud_type = AUD_TYPE_MP3;
            break;
        case A2DP_MEDIA_CODEC_MPEG2_4_AAC : 
            aud_type = AUD_TYPE_AAC;
            break;
        default : 
            aud_type = AUD_TYPE_NONE;
            break;
    }
    return aud_type;
}

/*
 * AVRCP only defines the protocol volume range. It cannot know how the board
 * maps that range to codec or amplifier gain, so products override this hook.
 */
void __attribute__((weak)) bt_stack_avrcp_volume_apply(uint8_t conidx, uint8_t volume)
{
    btos_event_t ev;

    (void)conidx;
#if (BT_STACK_CLASSIC_ROLE == BT_STACK_CLASSIC_SINK)
    ev.msg_body = btos_malloc(sizeof(btos_msg_t) + 1);
    if(ev.msg_body == NULL)
    {
        CLOGE("avrcp VOL_ALLOC");
        return;
    }

    ev.msg_body->msg_id = AUD_OS_VOLUME_EVT;
    ev.msg_body->param_len = 1;
    ev.msg_body->param[0] = volume & 0x7f;
    if(!btos_send_event(OS_TASK_ID_AUD, &ev, 0))
    {
        btos_free(ev.msg_body);
        CLOGE("avrcp VOL_SEND,v:%u", volume & 0x7f);
    }
#else
    (void)ev;
    (void)volume;
#endif
}

/*
 * A2DP Sink products normally own a decoder/player outside the BT stack. This
 * hook lets that player consume pass-through commands without coupling the
 * generic AVRCP callback to one audio implementation.
 */
void __attribute__((weak)) bt_stack_avrcp_playback_apply(uint8_t conidx, uint8_t key_id)
{
    (void)conidx;
    (void)key_id;
}

void bt_stack_a2dp_caps_set(uint8_t role, bt_a2dp_meida_caps_cfg_t *caps_cfg)
{
    CLOGD("a2dp caps set, role:%d", role);
    app_a2dp_set_media_caps(role, caps_cfg);
}

void bt_stack_a2dp_enable(bt_a2dp_cfg_t *a2dp_cfg)
{
    CLOGD("a2dp en, role:%d", a2dp_cfg->a2dp_role);
    app_a2dp_enable(a2dp_cfg->a2dp_role, a2dp_cfg->aac_support, &bt_a2dp_cb);
    app_avrcp_register(&bt_avrcp_cb);
}

void bt_stack_a2dp_disable(void)
{
    CLOGD("a2dp dis");
    app_a2dp_disable();
}

void bt_stack_a2dp_exit_sniff(uint8_t conidx)
{
    bt_stack_if_env_tag_t *env = bt_stack_if_get_env();
    bool exit_sniff = false;
    uint32_t protect = btos_protect();

    if ((env->bt_open == BT_STATE_OPENED) &&
        (env->bt_role == BT_STACK_CLASSIC_SOURCE) &&
        env->bt_classic_connected && (env->bt_classic_conidx == conidx) &&
        (env->bt_classic_sniff_mode == BT_SNIFF_MODE) &&
        !bt_stack_if_get_env()->bt_music_sniff_exit_pending) {
        bt_stack_if_get_env()->bt_music_sniff_exit_pending = true;
        exit_sniff = true;
    }
    btos_unprotect(protect);

    if (exit_sniff) {
        CLOGD("a2dp send: exit sniff,c:%u", conidx);
        bt_gap_exit_sniff(conidx);
    }
}

void bt_stack_a2dp_exit_sniff_complete(uint8_t conidx)
{
    uint32_t protect = btos_protect();

    if (bt_stack_if_get_env()->bt_classic_conidx == conidx) {
        bt_stack_if_get_env()->bt_music_sniff_exit_pending = false;
    }
    btos_unprotect(protect);
}

static bool bt_stack_a2dp_tx_acquire(void)
{
    bt_stack_if_env_tag_t *stack_env = bt_stack_if_get_env();
    bool send_media = false;
    bool report_full = false;
    uint16_t tx_pending;
    uint32_t protect = btos_protect();

    if(stack_env->bt_music_tx_pending < BT_STACK_A2DP_TX_PENDING_MAX)
    {
        stack_env->bt_music_tx_pending++;
        send_media = true;
    }
    else if(stack_env->bt_music_full == 0)
    {
        stack_env->bt_music_full = 1;
        report_full = true;
    }
    tx_pending = stack_env->bt_music_tx_pending;
    btos_unprotect(protect);

    if(report_full)
    {
        CLOGD("A2dp full,pending:%u", tx_pending);
    }

    return send_media;
}

bool bt_stack_a2dp_send_media_to_peer(uint8_t conidx, uint8_t frame_num, uint16_t len, uint8_t *data)
{
    btos_event_t ev;
    bt_a2dp_send_media_info_t *info;

    if((data == NULL) || (len == 0) || (frame_num == 0))
    {
        return false;
    }
    ev.msg_body = btos_malloc(sizeof(btos_msg_t) + sizeof(*info));
    if(ev.msg_body == NULL)
    {
        return false;
    }
    if(!bt_stack_a2dp_tx_acquire())
    {
        btos_free(ev.msg_body);
        return false;
    }
    ev.msg_body->msg_id = BT_OS_A2DP_SEND_MEDIA_EVT;
    ev.msg_body->param_len = sizeof(*info);
    info = (bt_a2dp_send_media_info_t *)ev.msg_body->param;
    info->conidx = conidx;
    info->frame_num = frame_num;
    info->len = len;
    info->data = data;

    /* Reserve credit before enqueueing; never block a timer or the BT task. */
    if(btos_send_event(OS_TASK_ID_BT, &ev, BTOS_TASK_NO_DELAY) != pdTRUE)
    {
        bt_stack_if_env_tag_t *stack_env = bt_stack_if_get_env();
        uint32_t protect = btos_protect();

        /* The stack never received this request: only undo the reservation. */
        if(stack_env->bt_music_tx_pending > 0)
        {
            stack_env->bt_music_tx_pending--;
        }
        if(stack_env->bt_music_tx_pending < BT_STACK_A2DP_TX_PENDING_MAX)
        {
            stack_env->bt_music_full = 0;
        }
        btos_unprotect(protect);
        btos_free(ev.msg_body);
        return false;
    }
    return true;
}

/* Called only by the BT task; every request has reserved its credit at enqueue. */
bool bt_stack_a2dp_send_media_handle(uint8_t conidx, uint8_t frame_num, uint16_t len,
                                    uint8_t *data)
{
    if(bt_stack_if_get_env()->bt_open != BT_STATE_OPENED)
    {
        /* A queued buffer must also be returned when BT closes before dispatch. */
        bt_a2dp_cb.cb_a2dp_media_rsp(conidx, data, BT_GAP_ERR_COMMAND_DISALLOWED);
        return false;
    }
    bt_stack_a2dp_exit_sniff(conidx);
    app_a2dp_send_media_to_peer(conidx, frame_num, len, data);
    return true;
}

void bt_stack_a2dp_send_media_complete(uint8_t conidx, uint8_t *data, uint16_t status)
{
    bt_stack_if_env_tag_t *stack_env = bt_stack_if_get_env();
    uint8_t stage = status >> 15;
    uint16_t send_status = status & 0x7f;
    bool release_pending = (stage == 1) || ((stage == 0) && (send_status != 0));
    bool report_error = false;
    bool report_full_clear = false;
    uint16_t tx_pending;
    uint32_t error_count = 0;
    uint32_t protect;

    if(release_pending)
    {
        protect = btos_protect();
        if(stack_env->bt_music_tx_pending > 0)
        {
            stack_env->bt_music_tx_pending--;
        }
        if(stack_env->bt_music_tx_pending < BT_STACK_A2DP_TX_PENDING_MAX)
        {
            report_full_clear = (stack_env->bt_music_full != 0);
            stack_env->bt_music_full = 0;
        }
        tx_pending = stack_env->bt_music_tx_pending;
        btos_unprotect(protect);
    }
    else
    {
        tx_pending = bt_stack_a2dp_tx_pending_get();
    }

    protect = btos_protect();
    if(send_status != 0)
    {
        s_a2dp_tx_error_count++;
        error_count = s_a2dp_tx_error_count;
        report_error = (error_count == 1) || ((error_count % 256) == 0);
    }
    else if(stage == 1)
    {
        s_a2dp_tx_error_count = 0;
    }
    btos_unprotect(protect);

    if(report_full_clear)
    {
        CLOGD("A2dp full clear,pending:%u", tx_pending);
    }
    if(report_error)
    {
        CLOGI("a2dp media rsp,c:%u,data:%p,sta:0x%x,pending:%u,err:%u",
              conidx, (void *)data, status, tx_pending, error_count);
    }
}

void bt_stack_a2dp_tx_pending_reset(void)
{
    bt_stack_if_env_tag_t *stack_env = bt_stack_if_get_env();
    uint32_t protect = btos_protect();

    stack_env->bt_music_tx_pending = 0;
    stack_env->bt_music_full = 0;
    s_a2dp_tx_error_count = 0;
    bt_stack_if_get_env()->bt_music_sniff_exit_pending = false;
    btos_unprotect(protect);
}

uint16_t bt_stack_a2dp_tx_pending_get(void)
{
    bt_stack_if_env_tag_t *stack_env = bt_stack_if_get_env();
    uint16_t tx_pending;
    uint32_t protect = btos_protect();

    tx_pending = stack_env->bt_music_tx_pending;
    btos_unprotect(protect);
    return tx_pending;
}

void bt_stack_a2dp_send_data(uint8_t conidx, uint8_t frame_num, uint16_t seq, uint16_t len, uint8_t *data)
{
    btos_event_t ev;
    bt_aud_pkt_info_t *pkt_info;
    uint16_t ev_len = sizeof(btos_msg_t) + sizeof(bt_aud_pkt_info_t);
    
    ev.msg_body = btos_malloc(ev_len);
    if(ev.msg_body == NULL)
    {
        CLOGE("a2dp audio event alloc failed,len:%u", len);
        app_bt_data_free(data);
        return;
    }
    ev.msg_body->msg_id = AUD_OS_RCV_DATA_EVT;
    ev.msg_body->param_len = sizeof(bt_aud_pkt_info_t);
    
    pkt_info = (bt_aud_pkt_info_t *)ev.msg_body->param;
    pkt_info->conidx = conidx;
    pkt_info->frame_num = frame_num;
    pkt_info->seq = seq;
    pkt_info->len = len;
    pkt_info->data = data;

    btos_send_event(OS_TASK_ID_AUD, &ev, BTOS_TASK_MAX_DELAY);
}

uint8_t bt_stack_a2dp_send_start(uint8_t conidx, uint8_t codec, uint8_t ch, uint16_t sample_rate)
{
    uint8_t status = BT_AUD_ERR_NO_ERROR;
    btos_event_t ev;
    aud_codec_info_t *aud_info;

    ev.msg_body = btos_malloc(sizeof(btos_msg_t) + sizeof(aud_codec_info_t));
    if(ev.msg_body == NULL)
    {
        CLOGE("a2dp start event alloc failed");
        return 0xff;
    }
    ev.msg_body->msg_id = AUD_OS_START_EVT;
    ev.msg_body->param_len = sizeof(aud_codec_info_t);

    aud_info = (aud_codec_info_t *)ev.msg_body->param;
    aud_info->conidx = conidx;
    aud_info->aud_type = a2dp_aud_type_switch(codec);
    aud_info->aud_ch = ch;
    aud_info->aud_sample = sample_rate;

    return btos_send_event(OS_TASK_ID_AUD, &ev, BTOS_TASK_MAX_DELAY);
}

void bt_stack_a2dp_send_stop(uint8_t conidx, uint8_t status)
{
    btos_event_t ev;

    ev.msg_body = btos_malloc(sizeof(btos_msg_t) + 2);
    if(ev.msg_body == NULL)
    {
        CLOGE("a2dp stop event alloc failed");
        return;
    }
    ev.msg_body->msg_id = AUD_OS_STOP_EVT;
    ev.msg_body->param_len = 2;
    *ev.msg_body->param = conidx;
    *(ev.msg_body->param + 1) = status;
    btos_send_event(OS_TASK_ID_AUD, &ev, BTOS_TASK_MAX_DELAY);
}

/**
 * @brief A2DP media data send complete notify.
 * @param conidx 
 * 
 * @note 
 *       
 */
void bt_stack_avrcp_local_volume_set(uint8_t conidx, uint8_t volume)
{
    bt_stack_if_env_tag_t *stack_env = bt_stack_if_get_env();

    volume &= 0x7f;
    stack_env->bt_avrcp_local_volume = volume;
    if(volume != 0)
    {
        stack_env->bt_avrcp_local_volume_before_mute = volume;
    }

    /* Apply hardware gain first, then publish the effective Target volume. */
    bt_stack_avrcp_volume_apply(conidx, volume);
    app_avrcp_local_volume_set(conidx, volume);
}

void bt_stack_avrcp_local_play_status_set(uint8_t conidx, uint8_t play_status)
{
    bt_stack_if_env_tag_t *stack_env = bt_stack_if_get_env();

    stack_env->bt_avrcp_local_play_status = play_status;
    /* Complete a pending PlaybackStatusChanged registration, when present. */
    app_avrcp_play_status_set(conidx, play_status);
}


/**
 * @brief A2DP connect update
 * @param conidx 
 * @param connected true when connected, false when disconnected
 */
void bt_stack_a2dp_connection_update(uint8_t conidx, bool connected)
{
    btos_event_t ev;
    
    ev.msg_body = btos_malloc(sizeof(btos_msg_t) + 1);
    if(ev.msg_body == NULL)
    {
        CLOGE("a2dp connection event alloc failed");
        return;
    }
    ev.msg_body->msg_id = AUD_OS_A2DP_CONNECTION_UPDATE_EVT;
    ev.msg_body->param_len = 1;
    
    // Use 0xFF to indicate a disconnected A2DP link.
    *ev.msg_body->param = connected ? conidx : 0xFF;
    
    btos_send_event(OS_TASK_ID_AUD, &ev, BTOS_TASK_MAX_DELAY);
    
    CLOGD("A2DP connection event sent: conidx=%d, connected=%d", conidx, connected);
}

#endif
