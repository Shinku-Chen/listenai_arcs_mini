/*
 * HFP source call-state dummy controls.
 */

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "ble_plf_config.h"
#include "ble_gap.h"
#include "bt_api.h"
#include "bt_hfp.h"
#include "bt_stack_cfg.h"
#include "bt_service.h"
#include "bt_classic_call_api.h"
#include "log_print.h"
#include "rtos_al.h"

#include "bt_hfp_dummy.h"

#if (BT_HFP_CALL_SOURCE_DUMMY || BT_CALL_SCO_SEND_DUMMY)

#include "bt_hfp_dummy_voice_data.inc"
#include "bt_hfp_dummy_ring_data.inc"

extern void app_bt_data_free(void *ptr);

#if BT_HFP_CALL_SOURCE_DUMMY
#define BT_HFP_DUMMY_CODEC_CONFIRM_TIMEOUT_MS    (500)

#ifndef BT_HFP_CALL_DUMMY_CODEC_TYPE
#define BT_HFP_CALL_DUMMY_CODEC_TYPE    HFP_MEDIA_CODEC_CVSD
#endif

static rtos_timer s_bt_hfp_dummy_codec_timer;
static uint8_t s_bt_hfp_dummy_codec_timer_conidx;
static uint8_t s_bt_hfp_dummy_codec_timer_type;
#endif

#if (BT_STACK_PRESENT && BT_CALL_PRESENT)
static bool s_bt_hfp_dummy_call_active;
static bool s_bt_hfp_dummy_ringing;
static bool s_bt_hfp_dummy_audio_requested;

#if BT_HFP_CALL_SOURCE_DUMMY
static void bt_hfp_dummy_codec_timer_stop(void)
{
    if(s_bt_hfp_dummy_codec_timer != NULL)
    {
        rtos_timer_stop(s_bt_hfp_dummy_codec_timer);
    }
}

static void bt_hfp_dummy_codec_timer_cb(rtos_timer timer)
{
    bt_stack_if_env_tag_t *stack_env = bt_stack_if_get_env();
    uint8_t fallback_codec = HFP_MEDIA_CODEC_CVSD;

    if((timer != s_bt_hfp_dummy_codec_timer) ||
       !bt_hfp_dummy_is_audio_active() ||
       s_bt_hfp_dummy_audio_requested ||
       (stack_env->bt_classic_hfp_connected != 1) ||
       (stack_env->bt_classic_conidx != s_bt_hfp_dummy_codec_timer_conidx) ||
       (stack_env->bt_call_sco_state != BT_CALL_SCO_STATE_IDLE))
    {
        return;
    }

    CLOGI("hfp codec confirm timeout,c:%u,req:%u,fallback:%u",
          s_bt_hfp_dummy_codec_timer_conidx,
          s_bt_hfp_dummy_codec_timer_type,
          fallback_codec);
    bt_hfp_dummy_request_audio(s_bt_hfp_dummy_codec_timer_conidx,
                               fallback_codec);
}

static void bt_hfp_dummy_codec_timer_start(uint8_t conidx, uint8_t codec_type)
{
    s_bt_hfp_dummy_codec_timer_conidx = conidx;
    s_bt_hfp_dummy_codec_timer_type = codec_type;

    if(s_bt_hfp_dummy_codec_timer == NULL)
    {
        s_bt_hfp_dummy_codec_timer = rtos_timer_create(
                NULL, false, BT_HFP_DUMMY_CODEC_CONFIRM_TIMEOUT_MS,
                bt_hfp_dummy_codec_timer_cb);
    }
    else
    {
        rtos_timer_stop(s_bt_hfp_dummy_codec_timer);
    }

    if(s_bt_hfp_dummy_codec_timer != NULL)
    {
        rtos_timer_start(s_bt_hfp_dummy_codec_timer);
    }
}
#endif

#if BT_CALL_SCO_SEND_DUMMY
#if BT_USE_ASIC_CVSD
#define BT_HFP_DUMMY_CVSD_PCM_SAMPLES    (60)
#define BT_HFP_DUMMY_CVSD_PCM_BYTES      (BT_HFP_DUMMY_CVSD_PCM_SAMPLES * 2)
#define BT_HFP_DUMMY_CVSD_PCM_POOL_SIZE  (6)
#define BT_HFP_DUMMY_CVSD_JUDGE_INIT     (0x0A)
#define BT_HFP_DUMMY_CVSD_DELTA_MIN      (0x2800)
#define BT_HFP_DUMMY_CVSD_DELTA_MAX      (0x140000)
#define BT_HFP_DUMMY_CVSD_LAST_DATA_MAX  (0x01FFFC00)
#endif

static uint32_t s_hfp_dummy_rx_count;
static uint16_t s_hfp_dummy_rx_status_count[4];
static uint16_t s_hfp_dummy_rx_other_count;
static uint32_t s_hfp_dummy_inactive_drop_count;
static uint32_t s_hfp_dummy_send_count;
static uint32_t s_hfp_dummy_voice_cvsd_packet_index;
static uint32_t s_hfp_dummy_voice_msbc_packet_index;
static uint32_t s_hfp_dummy_ring_cvsd_packet_index;
static uint32_t s_hfp_dummy_ring_msbc_packet_index;
#if BT_USE_ASIC_CVSD
static int16_t s_hfp_dummy_cvsd_pcm[BT_HFP_DUMMY_CVSD_PCM_POOL_SIZE]
                                     [BT_HFP_DUMMY_CVSD_PCM_SAMPLES];
static int32_t s_hfp_dummy_cvsd_last_data;
static int32_t s_hfp_dummy_cvsd_delta;
static uint16_t s_hfp_dummy_cvsd_judge;

static void bt_hfp_dummy_cvsd_decode(const uint8_t *cvsd, int16_t *pcm)
{
    uint16_t bit_index;
    uint8_t sample_index = 0;

    for(bit_index = 0; bit_index < (BT_HFP_DUMMY_VOICE_PACKET_LEN * 8); bit_index++)
    {
        uint8_t bit = (cvsd[bit_index >> 3] >> (bit_index & 7)) & 1;
        int32_t last_data;

        s_hfp_dummy_cvsd_judge = (uint16_t)((s_hfp_dummy_cvsd_judge << 1) | bit);
        if(((s_hfp_dummy_cvsd_judge & 0x0F) == 0) ||
           ((s_hfp_dummy_cvsd_judge & 0x0F) == 0x0F))
        {
            s_hfp_dummy_cvsd_delta += BT_HFP_DUMMY_CVSD_DELTA_MIN;
            if(s_hfp_dummy_cvsd_delta > BT_HFP_DUMMY_CVSD_DELTA_MAX)
            {
                s_hfp_dummy_cvsd_delta = BT_HFP_DUMMY_CVSD_DELTA_MAX;
            }
        }
        else
        {
            s_hfp_dummy_cvsd_delta -= (s_hfp_dummy_cvsd_delta + 512) >> 10;
            if(s_hfp_dummy_cvsd_delta < BT_HFP_DUMMY_CVSD_DELTA_MIN)
            {
                s_hfp_dummy_cvsd_delta = BT_HFP_DUMMY_CVSD_DELTA_MIN;
            }
        }

        if(s_hfp_dummy_cvsd_last_data > (BT_HFP_DUMMY_CVSD_LAST_DATA_MAX >> 4))
        {
            last_data = BT_HFP_DUMMY_CVSD_LAST_DATA_MAX >> 4;
        }
        else if(s_hfp_dummy_cvsd_last_data < -(BT_HFP_DUMMY_CVSD_LAST_DATA_MAX >> 4))
        {
            last_data = -(BT_HFP_DUMMY_CVSD_LAST_DATA_MAX >> 4);
        }
        else
        {
            last_data = s_hfp_dummy_cvsd_last_data;
        }

        last_data -= (last_data >= 0) ? ((last_data + 16) >> 5) :
                                        ((last_data - 16) >> 5);
        if(bit == 0)
        {
            s_hfp_dummy_cvsd_last_data = last_data + (s_hfp_dummy_cvsd_delta >> 4);
        }
        else
        {
            s_hfp_dummy_cvsd_last_data = last_data - (s_hfp_dummy_cvsd_delta >> 4);
        }

        if((bit_index & 7) == 7)
        {
            pcm[sample_index++] = (int16_t)(last_data >> 6);
        }
    }
}
#endif
#endif

void bt_hfp_dummy_set_call_active(bool active)
{
    s_bt_hfp_dummy_call_active = active;
    if(active)
    {
        s_bt_hfp_dummy_ringing = false;
    }
    else if(!s_bt_hfp_dummy_ringing)
    {
        s_bt_hfp_dummy_audio_requested = false;
    }
}

bool bt_hfp_dummy_is_call_active(void)
{
    return s_bt_hfp_dummy_call_active;
}

bool bt_hfp_dummy_is_ringing(void)
{
    return s_bt_hfp_dummy_ringing;
}

bool bt_hfp_dummy_is_audio_active(void)
{
    return s_bt_hfp_dummy_call_active || s_bt_hfp_dummy_ringing;
}

static void bt_hfp_dummy_set_ringing(bool ringing)
{
    s_bt_hfp_dummy_ringing = ringing;
    if(ringing)
    {
        s_bt_hfp_dummy_call_active = false;
    }
    else if(!s_bt_hfp_dummy_call_active)
    {
        s_bt_hfp_dummy_audio_requested = false;
    }
}

void bt_hfp_dummy_reset_media_state(void)
{
    bt_stack_hfp_tx_pending_reset();
#if BT_CALL_SCO_SEND_DUMMY
    s_hfp_dummy_rx_count = 0;
    memset(s_hfp_dummy_rx_status_count, 0, sizeof(s_hfp_dummy_rx_status_count));
    s_hfp_dummy_rx_other_count = 0;
    s_hfp_dummy_inactive_drop_count = 0;
    s_hfp_dummy_send_count = 0;
    s_hfp_dummy_voice_cvsd_packet_index = 0;
    s_hfp_dummy_voice_msbc_packet_index = 0;
    s_hfp_dummy_ring_cvsd_packet_index = 0;
    s_hfp_dummy_ring_msbc_packet_index = 0;
#if BT_USE_ASIC_CVSD
    s_hfp_dummy_cvsd_last_data = 0;
    s_hfp_dummy_cvsd_delta = 0;
    s_hfp_dummy_cvsd_judge = BT_HFP_DUMMY_CVSD_JUDGE_INIT;
#endif
#endif
}

void bt_hfp_dummy_audio_start_ind(void)
{
#if BT_HFP_CALL_SOURCE_DUMMY
    bt_hfp_dummy_codec_timer_stop();
#endif
#if BT_CALL_SCO_SEND_DUMMY
    if(!bt_hfp_dummy_is_ringing())
    {
        bt_hfp_dummy_set_call_active(true);
    }
#endif
    bt_hfp_dummy_reset_media_state();
}

void bt_hfp_dummy_audio_stop_ind(void)
{
#if BT_HFP_CALL_SOURCE_DUMMY
    bt_hfp_dummy_codec_timer_stop();
#endif
    bt_hfp_dummy_set_call_active(false);
    bt_hfp_dummy_set_ringing(false);
    bt_hfp_dummy_reset_media_state();
}

void bt_hfp_dummy_call_release_ind(uint8_t conidx)
{
    bt_hfp_dummy_audio_stop_ind();
#if BT_HFP_CALL_SOURCE_DUMMY
    bt_stack_hfp_send_stop(conidx, BT_ERROR_REMOTE_USER_TERM_CON);
#endif
}

bool bt_hfp_dummy_handle_media(uint8_t conidx, uint8_t pkt_sta, uint16_t len, uint8_t *data)
{
#if BT_CALL_SCO_SEND_DUMMY
    bt_stack_if_env_tag_t *stack_env = bt_stack_if_get_env();
    const uint8_t *dummy_packet = NULL;
    uint16_t dummy_packet_len = BT_HFP_DUMMY_VOICE_PACKET_LEN;
    uint32_t dummy_packet_index = 0;
    bool ringing;

    if(!bt_hfp_dummy_is_audio_active())
    {
        app_bt_data_free(data);
        s_hfp_dummy_inactive_drop_count++;
        if((s_hfp_dummy_inactive_drop_count % 256) == 0)
        {
            CLOGD("hfp dummy inactive drop:%d", s_hfp_dummy_inactive_drop_count);
        }
        return true;
    }

    bt_stack_hfp_send_data(conidx, pkt_sta, len, data);

    /* Ringing and active-call audio use different generated streams.  The
     * remote HF therefore hears a ringtone before answer and voice dummy data
     * after the call becomes active. */
    ringing = bt_hfp_dummy_is_ringing();

    if(pkt_sta < 4)
    {
        s_hfp_dummy_rx_status_count[pkt_sta]++;
    }
    else
    {
        s_hfp_dummy_rx_other_count++;
    }
    s_hfp_dummy_rx_count++;
    if((s_hfp_dummy_rx_count % 256) == 0)
    {
        CLOGI("hfp sco rx,ok:%u,invalid:%u,lost:%u,partial:%u,other:%u,len:%u,codec:%u,tx:%u,pending:%u",
              s_hfp_dummy_rx_status_count[0], s_hfp_dummy_rx_status_count[1],
              s_hfp_dummy_rx_status_count[2], s_hfp_dummy_rx_status_count[3],
              s_hfp_dummy_rx_other_count, len, stack_env->bt_call_codec_type,
              s_hfp_dummy_send_count,
              bt_stack_hfp_tx_pending_get());
        memset(s_hfp_dummy_rx_status_count, 0, sizeof(s_hfp_dummy_rx_status_count));
        s_hfp_dummy_rx_other_count = 0;
    }

    if(bt_stack_hfp_tx_pending_get() < BT_STACK_HFP_TX_PENDING_MAX)
    {
        if(stack_env->bt_call_codec_type == HFP_MEDIA_CODEC_MSBC)
        {
            if(ringing)
            {
                dummy_packet_index = s_hfp_dummy_ring_msbc_packet_index++ % BT_HFP_DUMMY_RING_MSBC_PACKETS;
                dummy_packet = &s_bt_hfp_dummy_ring_msbc[dummy_packet_index * BT_HFP_DUMMY_RING_PACKET_LEN];
                dummy_packet_len = BT_HFP_DUMMY_RING_PACKET_LEN;
            }
            else
            {
                dummy_packet_index = s_hfp_dummy_voice_msbc_packet_index++ % BT_HFP_DUMMY_VOICE_MSBC_PACKETS;
                dummy_packet = &s_bt_hfp_dummy_voice_msbc[dummy_packet_index * BT_HFP_DUMMY_VOICE_PACKET_LEN];
            }
        }
        else
        {
            if(ringing)
            {
                dummy_packet_index = s_hfp_dummy_ring_cvsd_packet_index++ % BT_HFP_DUMMY_RING_CVSD_PACKETS;
                dummy_packet = &s_bt_hfp_dummy_ring_cvsd[dummy_packet_index * BT_HFP_DUMMY_RING_PACKET_LEN];
                dummy_packet_len = BT_HFP_DUMMY_RING_PACKET_LEN;
            }
            else
            {
                dummy_packet_index = s_hfp_dummy_voice_cvsd_packet_index++ % BT_HFP_DUMMY_VOICE_CVSD_PACKETS;
                dummy_packet = &s_bt_hfp_dummy_voice_cvsd[dummy_packet_index * BT_HFP_DUMMY_VOICE_PACKET_LEN];
            }
            /* ASIC CVSD consumes PCM16; software CVSD consumes the raw 60-byte frame. */
#if BT_USE_ASIC_CVSD
            uint8_t pcm_pool_index = s_hfp_dummy_send_count % BT_HFP_DUMMY_CVSD_PCM_POOL_SIZE;

            bt_hfp_dummy_cvsd_decode(dummy_packet, s_hfp_dummy_cvsd_pcm[pcm_pool_index]);
            dummy_packet = (uint8_t *)s_hfp_dummy_cvsd_pcm[pcm_pool_index];
            dummy_packet_len = BT_HFP_DUMMY_CVSD_PCM_BYTES;
#endif
        }
        if(bt_stack_hfp_send_media_to_peer(conidx, dummy_packet_len, (uint8_t *)dummy_packet))
        {
            s_hfp_dummy_send_count++;
        }
    }



    return true;
#else
    return false;
#endif
}

#if BT_HFP_CALL_SOURCE_DUMMY
bool bt_hfp_dummy_request_audio(uint8_t conidx, uint8_t codec_type)
{
    if(!bt_hfp_dummy_is_audio_active() || s_bt_hfp_dummy_audio_requested)
    {
        CLOGD("bt_hfp_dummy request audio ignored, active:%d, ring:%d, audio_req:%d",
              s_bt_hfp_dummy_call_active, s_bt_hfp_dummy_ringing,
              s_bt_hfp_dummy_audio_requested);
        return false;
    }

    CLOGD("bt_hfp_dummy_request_audio, conidx:%d, codec:%d", conidx, codec_type);
    if(bt_stack_hfp_call_add_audio(conidx, codec_type))
    {
        s_bt_hfp_dummy_audio_requested = true;
        bt_hfp_dummy_codec_timer_stop();
        return true;
    }
    return false;
}

void bt_hfp_dummy_audio_start_failed_ind(uint8_t conidx, uint8_t codec_type,
                                         uint16_t status)
{
    bool retry_cvsd = bt_hfp_dummy_is_audio_active() &&
                      s_bt_hfp_dummy_audio_requested &&
                      (codec_type == HFP_MEDIA_CODEC_MSBC) &&
                      (status == CO_ERROR_UNSUPPORTED_LMP_PARAM_VALUE);

    s_bt_hfp_dummy_audio_requested = false;
    if(retry_cvsd)
    {
        CLOGI("hfp audio retry cvsd,c:%u,status:0x%x", conidx, status);
        bt_hfp_dummy_request_audio(conidx, HFP_MEDIA_CODEC_CVSD);
    }
}
#endif

static bool bt_hfp_dummy_get_current_conidx(uint8_t *conidx)
{
    bt_stack_if_env_tag_t *stack_env = bt_stack_if_get_env();

    if((stack_env->bt_open != BT_STATE_OPENED) ||
       (stack_env->bt_classic_hfp_connected != 1))
    {
        CLOGE("bt_hfp_dummy not ready, bt_open:%d, hfp:%d",
              stack_env->bt_open,
              stack_env->bt_classic_hfp_connected);
        return false;
    }

    *conidx = stack_env->bt_classic_conidx;
    return true;
}

static void bt_hfp_dummy_exit_sniff(uint8_t conidx)
{
    bt_stack_if_env_tag_t *stack_env = bt_stack_if_get_env();

    if(stack_env->bt_classic_sniff_mode == BT_SNIFF_MODE)
    {
        bt_gap_exit_sniff(conidx);
    }
}

static void bt_hfp_dummy_reset_send_state(void)
{
    bt_stack_hfp_tx_pending_reset();
}
#endif

#if BT_HFP_CALL_SOURCE_DUMMY
bool bt_hfp_dummy_ring_current(void)
{
#if (BT_STACK_PRESENT && BT_CALL_PRESENT)
    uint8_t conidx;
    bt_stack_if_env_tag_t *stack_env = bt_stack_if_get_env();
    uint8_t codec_type = stack_env->bt_call_codec_type;

    if((codec_type != HFP_MEDIA_CODEC_CVSD) &&
       (codec_type != HFP_MEDIA_CODEC_MSBC))
    {
        codec_type = BT_HFP_CALL_DUMMY_CODEC_TYPE;
    }

    if(!bt_hfp_dummy_get_current_conidx(&conidx))
    {
        return false;
    }

    CLOGD("bt_hfp_dummy_ring_current, conidx:%d", conidx);
    bt_hfp_dummy_exit_sniff(conidx);
    bt_hfp_dummy_reset_send_state();
    bt_hfp_dummy_set_ringing(true);
    app_hfp_call_incomming(conidx, 0);
    app_hfp_set_codec_type(conidx, codec_type);
    bt_hfp_dummy_codec_timer_start(conidx, codec_type);
    app_bt_set_asic_cvsd_en(BT_USE_ASIC_CVSD);
    return true;
#else
    return false;
#endif
}

bool bt_hfp_dummy_answer_current(void)
{
#if (BT_STACK_PRESENT && BT_CALL_PRESENT)
    uint8_t conidx;
    bool ring_audio_started;
    bt_stack_if_env_tag_t *stack_env = bt_stack_if_get_env();
    uint8_t codec_type = stack_env->bt_call_codec_type;

    if((codec_type != HFP_MEDIA_CODEC_CVSD) &&
       (codec_type != HFP_MEDIA_CODEC_MSBC))
    {
        codec_type = BT_HFP_CALL_DUMMY_CODEC_TYPE;
    }

    if(!bt_hfp_dummy_get_current_conidx(&conidx))
    {
        return false;
    }

    CLOGD("bt_hfp_dummy_answer_current, conidx:%d", conidx);
    if(bt_hfp_dummy_is_call_active())
    {
        bt_stack_if_env_tag_t *stack_env = bt_stack_if_get_env();

        CLOGD("bt_hfp_dummy answer ignored, call already active, sco:%d, audio_req:%d",
              stack_env->bt_call_sco_state,
              s_bt_hfp_dummy_audio_requested);
        return true;
    }

    bt_hfp_dummy_exit_sniff(conidx);
    bt_hfp_dummy_reset_send_state();
    ring_audio_started = bt_hfp_dummy_is_ringing() &&
                         (stack_env->bt_call_sco_state != BT_CALL_SCO_STATE_IDLE);

    bt_hfp_dummy_set_call_active(true);
    if(!ring_audio_started)
    {
        app_hfp_set_codec_type(conidx, codec_type);
        bt_hfp_dummy_codec_timer_start(conidx, codec_type);
    }
    app_hfp_call_start(conidx, 0);
    app_bt_set_asic_cvsd_en(BT_USE_ASIC_CVSD);
    if(!ring_audio_started)
    {
        bt_hfp_dummy_request_audio(conidx, codec_type);
    }
    return true;
#else
    return false;
#endif
}

bool bt_hfp_dummy_hangup_current(void)
{
#if (BT_STACK_PRESENT && BT_CALL_PRESENT)
    uint8_t conidx;

    if(!bt_hfp_dummy_get_current_conidx(&conidx))
    {
        return false;
    }

    CLOGD("bt_hfp_dummy_hangup_current, conidx:%d", conidx);
    CLOGD("bt_hfp_dummy hangup state, active:%d, ring:%d, audio_req:%d, sco:%d",
          s_bt_hfp_dummy_call_active,
          s_bt_hfp_dummy_ringing,
          s_bt_hfp_dummy_audio_requested,
          bt_stack_if_get_env()->bt_call_sco_state);
    bt_hfp_dummy_set_call_active(false);
    bt_hfp_dummy_set_ringing(false);
    bt_hfp_dummy_reset_send_state();
    bt_stack_hfp_send_stop(conidx, BT_ERROR_REMOTE_USER_TERM_CON);
    bt_stack_hfp_call_remove_audio(conidx, BT_ERROR_REMOTE_USER_TERM_CON);
    app_hfp_call_end(conidx, 0);
    bt_hfp_dummy_reset_send_state();
    return true;
#else
    return false;
#endif
}
#endif
#endif
