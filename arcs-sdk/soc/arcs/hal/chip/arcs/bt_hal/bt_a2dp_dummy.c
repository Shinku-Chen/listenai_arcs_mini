/*
 * A2DP source music dummy sender.
 */

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "log_print.h"
#include "btos_al.h"
#include "ble_plf_config.h"
#include "bt_stack_cfg.h"
#include "bt_service.h"
#include "bt_classic_media_api.h"
#include "bt_a2dp_dummy.h"

#if BT_MUSIC_SOURCE_SEND_DUMMY
#if (BT_STACK_PRESENT && BT_MUSIC_PRESENT)
#include "bt_a2dp.h"
#include "bt_avrcp.h"

#define SBC_DUMMY_FRAME_MAX_LEN          (77)
#define SBC_DUMMY_FRAMES_PER_PACKET      (8)
#define SBC_DUMMY_PACKET_MAX_LEN         (SBC_DUMMY_FRAME_MAX_LEN * SBC_DUMMY_FRAMES_PER_PACKET)
#define SBC_DUMMY_FRAME_SAMPLES          (128)
#define SBC_DUMMY_SAMPLE_RATE             (44100)
#define SBC_DUMMY_US_PER_SECOND          (1000000)
#define SBC_DUMMY_US_PER_MS              (1000)
#define SBC_DUMMY_PACKET_DURATION_NUM    (SBC_DUMMY_FRAME_SAMPLES * SBC_DUMMY_FRAMES_PER_PACKET * SBC_DUMMY_US_PER_SECOND)

extern int btos_timer_change(TimerHandle_t timer, unsigned int milli_seconds);

#include "hetangyuese_sbc_data.inc"

static TimerHandle_t sbc_dummy_timer = NULL;
static uint8_t sbc_dummy_peer_conidx = 0xff;
static bool sbc_dummy_a2dp_started = false;
static bool sbc_dummy_start_pending = false;
static bool sbc_dummy_send_enabled = false;
static uint32_t sbc_dummy_data_offset = 0;
static uint32_t sbc_dummy_pacing_remainder = 0;
static uint8_t sbc_dummy_packet[SBC_DUMMY_PACKET_MAX_LEN];

static void bt_music_dummy_reset_send_state(void)
{
    sbc_dummy_send_enabled = false;

    if(sbc_dummy_timer != NULL)
    {
        btos_timer_cancel(sbc_dummy_timer);
        sbc_dummy_timer = NULL;
    }

    sbc_dummy_peer_conidx = 0xff;
    sbc_dummy_start_pending = false;
    sbc_dummy_data_offset = 0;
    sbc_dummy_pacing_remainder = 0;
    memset(sbc_dummy_packet, 0, sizeof(sbc_dummy_packet));
}

static void bt_music_dummy_stop_send(void)
{
    uint8_t conidx = sbc_dummy_peer_conidx;

    bt_music_dummy_reset_send_state();

    if(conidx != 0xff)
    {
        app_avrcp_play_status_set(conidx, BT_AVRCP_PLAYBACK_STATUS_PAUSED);
    }
}

static uint16_t sbc_dummy_frame_len(const uint8_t *frame)
{
    uint8_t header = frame[1];
    uint8_t bitpool = frame[2];
    uint8_t blocks = 4 * (((header >> 4) & 0x03) + 1);
    uint8_t channel_mode = (header >> 2) & 0x03;
    uint8_t channels = (channel_mode == 0) ? 1 : 2;
    uint8_t subbands = (header & 0x01) ? 8 : 4;
    uint16_t scale_factor_bytes = (4 * subbands * channels) / 8;
    uint16_t audio_bytes;

    if((frame[0] != 0x9C) || (bitpool == 0))
    {
        return 0;
    }

    if((channel_mode == 0) || (channel_mode == 1))
    {
        audio_bytes = (blocks * channels * bitpool + 7) / 8;
    }
    else
    {
        uint8_t joint_bits = (channel_mode == 3) ? subbands : 0;
        audio_bytes = (joint_bits + blocks * bitpool + 7) / 8;
    }

    return 4 + scale_factor_bytes + audio_bytes;
}

static uint32_t sbc_dummy_next_delay_ms(void)
{
    uint64_t due = (uint64_t)SBC_DUMMY_PACKET_DURATION_NUM + sbc_dummy_pacing_remainder;
    uint32_t denominator = SBC_DUMMY_SAMPLE_RATE * SBC_DUMMY_US_PER_MS;
    uint32_t delay_ms = due / denominator;

    sbc_dummy_pacing_remainder = due - ((uint64_t)delay_ms * denominator);
    return delay_ms ? delay_ms : 1;
}

static uint16_t sbc_dummy_fill_packet(uint8_t *packet)
{
    uint16_t copied = 0;

    for(uint8_t frame = 0; frame < SBC_DUMMY_FRAMES_PER_PACKET; frame++)
    {
        uint16_t frame_len;

        if(sbc_dummy_data_offset >= sizeof(sbc_dummy_data))
        {
            sbc_dummy_data_offset = 0;
        }

        frame_len = sbc_dummy_frame_len(&sbc_dummy_data[sbc_dummy_data_offset]);
        if((frame_len == 0) || (frame_len > SBC_DUMMY_FRAME_MAX_LEN) ||
           ((sbc_dummy_data_offset + frame_len) > sizeof(sbc_dummy_data)) ||
           ((copied + frame_len) > SBC_DUMMY_PACKET_MAX_LEN))
        {
            sbc_dummy_data_offset = 0;
            frame_len = sbc_dummy_frame_len(sbc_dummy_data);
        }

        memcpy(&packet[copied], &sbc_dummy_data[sbc_dummy_data_offset], frame_len);
        copied += frame_len;
        sbc_dummy_data_offset += frame_len;
    }

    return copied;
}

static void bt_music_dummy_send_cb(TimerHandle_t time_id)
{
    bt_stack_if_env_tag_t *stack_env = bt_stack_if_get_env();
    uint16_t sbc_dummy_packet_len;

    if((time_id != sbc_dummy_timer) || !sbc_dummy_send_enabled)
    {
        return;
    }

    if((sbc_dummy_peer_conidx == 0xff) ||
       !sbc_dummy_a2dp_started ||
       (stack_env->bt_classic_a2dp_connected != 1) ||
       (stack_env->bt_open != BT_STATE_OPENED))
    {
        bt_music_dummy_reset_send_state();
        return;
    }

    sbc_dummy_packet_len = sbc_dummy_fill_packet(sbc_dummy_packet);
    bt_stack_a2dp_send_media_to_peer(sbc_dummy_peer_conidx,
                                     SBC_DUMMY_FRAMES_PER_PACKET,
                                     sbc_dummy_packet_len,
                                     sbc_dummy_packet);

    if((sbc_dummy_timer != NULL) && sbc_dummy_send_enabled)
    {
        btos_timer_change(sbc_dummy_timer, sbc_dummy_next_delay_ms());
    }
}

bool bt_music_dummy_start(uint8_t conidx)
{
    CLOGD("bt_music_dummy_start, conidx:%d", conidx);

    sbc_dummy_peer_conidx = conidx;

    if(sbc_dummy_timer == NULL)
    {
        sbc_dummy_data_offset = 0;
        sbc_dummy_pacing_remainder = 0;
        memset(sbc_dummy_packet, 0, sizeof(sbc_dummy_packet));
        sbc_dummy_timer = btos_timer_creat(TIMER_TYPE_SINGLE,
                                           sbc_dummy_next_delay_ms(),
                                           bt_music_dummy_send_cb);
        if(sbc_dummy_timer == NULL)
        {
            CLOGE("bt_music_dummy_start failed");
            return false;
        }
    }

    sbc_dummy_send_enabled = true;
    app_avrcp_play_status_set(conidx, BT_AVRCP_PLAYBACK_STATUS_PLAYING);
    return true;
}

bool bt_music_dummy_start_current(void)
{
    bt_stack_if_env_tag_t *stack_env = bt_stack_if_get_env();
    uint8_t conidx = stack_env->bt_classic_conidx;

    if((stack_env->bt_open != BT_STATE_OPENED) ||
       (stack_env->bt_classic_a2dp_connected != 1))
    {
        CLOGE("bt_music_dummy_start_current failed, bt_open:%d, a2dp:%d",
              stack_env->bt_open,
              stack_env->bt_classic_a2dp_connected);
        return false;
    }

    sbc_dummy_peer_conidx = conidx;
    sbc_dummy_start_pending = true;

    if(stack_env->bt_classic_sniff_mode == BT_SNIFF_MODE)
    {
        CLOGD("a2dp dummy start: exit sniff before START,c:%u", conidx);
        bt_gap_exit_sniff(conidx);
    }

    if(sbc_dummy_a2dp_started && (sbc_dummy_peer_conidx == conidx))
    {
        sbc_dummy_start_pending = false;
        return bt_music_dummy_start(conidx);
    }

    app_a2dp_start(conidx);
    return true;
}

void bt_music_dummy_a2dp_start_ind(uint8_t conidx)
{
    CLOGD("bt_music_dummy_a2dp_start_ind, conidx:%d, pending:%d",
          conidx,
          sbc_dummy_start_pending);

    sbc_dummy_peer_conidx = conidx;
    sbc_dummy_a2dp_started = true;

    if(sbc_dummy_start_pending)
    {
        sbc_dummy_start_pending = false;
        bt_music_dummy_start(conidx);
    }
}

void bt_music_dummy_a2dp_stop_ind(void)
{
    CLOGD("bt_music_dummy_a2dp_stop_ind");

    sbc_dummy_a2dp_started = false;
    sbc_dummy_start_pending = false;
    bt_music_dummy_stop_send();
}

void bt_music_dummy_stop(void)
{
    uint8_t conidx = sbc_dummy_peer_conidx;
    bool a2dp_started = sbc_dummy_a2dp_started;

    CLOGD("bt_music_dummy_stop");

    bt_music_dummy_stop_send();
    sbc_dummy_a2dp_started = false;

    if((conidx != 0xff) && a2dp_started)
    {
        app_a2dp_suspend(conidx);
    }
}

bool bt_music_dummy_is_running(void)
{
    return sbc_dummy_timer != NULL;
}
#endif
#endif
