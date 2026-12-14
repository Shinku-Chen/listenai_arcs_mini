#include <string.h>

#include "aud_dac.h"
#include "aud_mgr_buf.h"
#include "aud_mgr_call.h"
#include "app_call_codec.h"

#define AUD_CALL_PCM_CHUNK_SIZE       (240)
#define AUD_CALL_PCM_BUFFER_SIZE      (AUD_CALL_PCM_CHUNK_SIZE * 24)
#define AUD_CALL_START_CHUNKS         (4)
#define AUD_CALL_RING_SAMPLE_RATE     (16000)
#define AUD_CALL_RING_FRAME_MS        (20)
#define AUD_CALL_RING_FRAME_SIZE      (AUD_CALL_RING_SAMPLE_RATE * AUD_CALL_RING_FRAME_MS / 1000 * 2)
#define AUD_CALL_RING_ON_FRAMES       (50)
#define AUD_CALL_RING_PERIOD_FRAMES   (150)
#define AUD_CALL_CVSD_PACKET_MAX      (60)
#define AUD_CALL_MSBC_PACKET_MAX      (57)

typedef struct aud_mgr_call
{
    uint16_t generation;
    uint8_t audio_type;
    uint8_t playing;
    uint8_t started_indicated;
    uint16_t ring_frame_count;
    uint32_t ring_phase_a;
    uint32_t ring_phase_b;
    aud_play_info_t play_info;
    aud_buf_info_t pcm_buf;
    uint8_t play_buf[AUD_CALL_RING_FRAME_SIZE];
    aud_cb_t *audio_cb;
} aud_mgr_call_t;

typedef struct aud_call_play_ind
{
    uint16_t generation;
    uint8_t status;
} aud_call_play_ind_t;

static aud_mgr_call_t *call_mgr_env;
static uint16_t call_generation;

static void *app_mgr_call_play_isr(uint8_t status)
{
    aud_call_play_ind_t ind;

    if(call_mgr_env == NULL)
    {
        return NULL;
    }

    ind.generation = call_mgr_env->generation;
    ind.status = status;
    aud_send_isr_msg_to_mgr(AUD_MSG_PLAY_DATA_IND, sizeof(ind), &ind);
    return NULL;
}

static void app_mgr_call_fill_ring_frame(void)
{
    static const int16_t sine_table[16] = {
        0, 3061, 5657, 7391, 8000, 7391, 5657, 3061,
        0, -3061, -5657, -7391, -8000, -7391, -5657, -3061
    };
    int16_t *pcm = (int16_t *)call_mgr_env->play_buf;
    uint16_t sample_count = AUD_CALL_RING_FRAME_SIZE / 2;
    uint16_t i;

    if(call_mgr_env->ring_frame_count >= AUD_CALL_RING_ON_FRAMES)
    {
        memset(pcm, 0, AUD_CALL_RING_FRAME_SIZE);
    }
    else
    {
        for(i = 0; i < sample_count; i++)
        {
            uint8_t index_a = (uint8_t)(call_mgr_env->ring_phase_a >> 16) & 0x0F;
            uint8_t index_b = (uint8_t)(call_mgr_env->ring_phase_b >> 16) & 0x0F;

            pcm[i] = (int16_t)((sine_table[index_a] + sine_table[index_b]) / 2);
            call_mgr_env->ring_phase_a += 28836;
            call_mgr_env->ring_phase_b += 31457;
        }
    }

    call_mgr_env->ring_frame_count++;
    if(call_mgr_env->ring_frame_count >= AUD_CALL_RING_PERIOD_FRAMES)
    {
        call_mgr_env->ring_frame_count = 0;
    }
}

static void app_mgr_call_start_dac(uint16_t play_len)
{
    aud_dac_out_cfg_t dac_cfg;

    memset(&dac_cfg, 0, sizeof(dac_cfg));
    dac_cfg.ch = 1;
    dac_cfg.out_bits = 16;
    dac_cfg.sample_rate = call_mgr_env->play_info.aud_sample;
    dac_cfg.play_len = play_len;
    dac_cfg.play_buf = call_mgr_env->play_buf;
    dac_cfg.play_cb = app_mgr_call_play_isr;

    if(app_dac_out_init(&dac_cfg))
    {
        call_mgr_env->playing = 1;
        if(!call_mgr_env->started_indicated &&
           (call_mgr_env->audio_type != AUD_TYPE_TONE))
        {
            call_mgr_env->started_indicated = 1;
            call_mgr_env->audio_cb->cb_aud_start_ind(call_mgr_env->audio_type,
                                                      AUD_ERROR_NO);
        }
    }
    else
    {
        CLOGE("call dac init failed,type:%u", call_mgr_env->audio_type);
    }
}

static void app_mgr_call_play_next(void)
{
    aud_dac_out_cfg_t dac_cfg;
    uint16_t play_len;

    if(call_mgr_env->audio_type == AUD_TYPE_TONE)
    {
        play_len = AUD_CALL_RING_FRAME_SIZE;
        app_mgr_call_fill_ring_frame();
    }
    else
    {
        play_len = AUD_CALL_PCM_CHUNK_SIZE;
        if(aud_buf_data_out(&call_mgr_env->pcm_buf, play_len,
                            call_mgr_env->play_buf) != play_len)
        {
            memset(call_mgr_env->play_buf, 0, play_len);
        }
    }

    memset(&dac_cfg, 0, sizeof(dac_cfg));
    dac_cfg.ch = 1;
    dac_cfg.out_bits = 16;
    dac_cfg.sample_rate = call_mgr_env->play_info.aud_sample;
    dac_cfg.play_len = play_len;
    dac_cfg.play_buf = call_mgr_env->play_buf;
    dac_cfg.play_cb = app_mgr_call_play_isr;
    app_dac_out_play(&dac_cfg);
}

static void app_mgr_call_pcm_in(uint16_t len, const uint8_t *data)
{
    uint16_t free_len;

    if((len == 0) || (data == NULL))
    {
        return;
    }

    len &= (uint16_t)~1U;
    if(len > call_mgr_env->pcm_buf.buf_size)
    {
        data += len - call_mgr_env->pcm_buf.buf_size;
        len = call_mgr_env->pcm_buf.buf_size;
    }

    free_len = aud_buf_free_len(&call_mgr_env->pcm_buf);
    if(free_len < len)
    {
        uint8_t discard[AUD_CALL_PCM_CHUNK_SIZE];

        while((free_len < len) &&
              (aud_buf_data_len(&call_mgr_env->pcm_buf) >= sizeof(discard)))
        {
            aud_buf_data_out(&call_mgr_env->pcm_buf, sizeof(discard), discard);
            free_len = aud_buf_free_len(&call_mgr_env->pcm_buf);
        }
    }

    aud_buf_data_in(&call_mgr_env->pcm_buf, len, (uint8_t *)data);
    if(!call_mgr_env->playing &&
       (aud_buf_data_len(&call_mgr_env->pcm_buf) >=
        (AUD_CALL_PCM_CHUNK_SIZE * AUD_CALL_START_CHUNKS)))
    {
        aud_buf_data_out(&call_mgr_env->pcm_buf, AUD_CALL_PCM_CHUNK_SIZE,
                         call_mgr_env->play_buf);
        app_mgr_call_start_dac(AUD_CALL_PCM_CHUNK_SIZE);
    }
}

static void app_mgr_call_receive(uint16_t len, uint8_t *msg_data)
{
    bt_call_pkt_info_t *packet = (bt_call_pkt_info_t *)msg_data;
    int16_t pcm[APP_CALL_PCM_SAMPLES_MAX];
    uint16_t out_samples = 0;

    if((call_mgr_env == NULL) || (msg_data == NULL) ||
       (len < sizeof(*packet)))
    {
        return;
    }

    if((packet->data == NULL) || (packet->len == 0) ||
       ((call_mgr_env->audio_type == AUD_TYPE_CVSD) &&
        (packet->len > AUD_CALL_CVSD_PACKET_MAX)) ||
       ((call_mgr_env->audio_type == AUD_TYPE_MSBC) &&
        (packet->len > AUD_CALL_MSBC_PACKET_MAX)))
    {
        return;
    }

    if(call_mgr_env->audio_type == AUD_TYPE_CVSD)
    {
        app_cvsd_decode_packet(packet->len, packet->data,
                               packet->pkt_sta == 0,
                               &out_samples, pcm);
    }
    else if(call_mgr_env->audio_type == AUD_TYPE_MSBC)
    {
        app_msbc_decode_packet(packet->len, packet->data,
                               packet->pkt_sta == 0,
                               &out_samples, pcm);
    }

    if(out_samples != 0)
    {
        app_mgr_call_pcm_in(out_samples * sizeof(int16_t),
                            (const uint8_t *)pcm);
    }
}

static uint16_t app_mgr_call_start_common(uint8_t audio_type,
                                          aud_play_info_t *aud_info,
                                          aud_cb_t *audio_cb)
{
    uint8_t status = AUD_ERROR_NO;

    if((aud_info == NULL) || (audio_cb == NULL) || (call_mgr_env != NULL))
    {
        return AUD_ERROR_PARAM_UNAVAILE;
    }

    call_mgr_env = AUD_MALLOC(sizeof(*call_mgr_env));
    if(call_mgr_env == NULL)
    {
        return AUD_ERROR_BUF_NO_RESOURCE;
    }
    memset(call_mgr_env, 0, sizeof(*call_mgr_env));
    call_mgr_env->generation = ++call_generation;
    call_mgr_env->audio_type = audio_type;
    call_mgr_env->audio_cb = audio_cb;
    memcpy(&call_mgr_env->play_info, aud_info, sizeof(*aud_info));

    if(audio_type == AUD_TYPE_TONE)
    {
        call_mgr_env->play_info.aud_sample = AUD_CALL_RING_SAMPLE_RATE;
        app_mgr_call_fill_ring_frame();
        app_mgr_call_start_dac(AUD_CALL_RING_FRAME_SIZE);
        if(!call_mgr_env->playing)
        {
            status = AUD_ERROR_PARAM_UNAVAILE;
        }
    }
    else
    {
        status = aud_buf_init(&call_mgr_env->pcm_buf, AUD_CALL_PCM_BUFFER_SIZE);
        if((status == AUD_ERROR_NO) && (audio_type == AUD_TYPE_CVSD))
        {
            status = app_cvsd_start(call_mgr_env->play_info.dummy != 0);
        }
        else if((status == AUD_ERROR_NO) && (audio_type == AUD_TYPE_MSBC))
        {
            status = app_msbc_start();
        }
    }

    if(status != AUD_ERROR_NO)
    {
        aud_buf_deinit(&call_mgr_env->pcm_buf);
        AUD_FREE(call_mgr_env);
        call_mgr_env = NULL;
        return status;
    }

    CLOGI("call audio start,type:%u,sample:%u", audio_type,
          aud_info->aud_sample);
    if(audio_type == AUD_TYPE_TONE)
    {
        call_mgr_env->started_indicated = 1;
        audio_cb->cb_aud_start_ind(audio_type, AUD_ERROR_NO);
    }
    return AUD_ERROR_NO;
}

static uint16_t app_mgr_cvsd_start(aud_play_info_t *aud_info,
                                    aud_cb_t *audio_cb,
                                    aud_3party_process_t *aud_3party_process)
{
    (void)aud_3party_process;
    return app_mgr_call_start_common(AUD_TYPE_CVSD, aud_info, audio_cb);
}

static uint16_t app_mgr_msbc_start(aud_play_info_t *aud_info,
                                    aud_cb_t *audio_cb,
                                    aud_3party_process_t *aud_3party_process)
{
    (void)aud_3party_process;
    return app_mgr_call_start_common(AUD_TYPE_MSBC, aud_info, audio_cb);
}

static uint16_t app_mgr_ring_start(aud_play_info_t *aud_info,
                                    aud_cb_t *audio_cb,
                                    aud_3party_process_t *aud_3party_process)
{
    (void)aud_3party_process;
    return app_mgr_call_start_common(AUD_TYPE_TONE, aud_info, audio_cb);
}

static uint16_t app_mgr_call_stop(void)
{
    aud_cb_t *audio_cb;
    uint8_t audio_type;

    if(call_mgr_env == NULL)
    {
        return AUD_ERROR_NO;
    }

    audio_cb = call_mgr_env->audio_cb;
    audio_type = call_mgr_env->audio_type;
    if(call_mgr_env->playing)
    {
        app_dac_out_stop();
    }
    if(audio_type == AUD_TYPE_CVSD)
    {
        app_cvsd_stop();
    }
    else if(audio_type == AUD_TYPE_MSBC)
    {
        app_msbc_stop();
    }
    aud_buf_deinit(&call_mgr_env->pcm_buf);
    AUD_FREE(call_mgr_env);
    call_mgr_env = NULL;

    CLOGI("call audio stop,type:%u", audio_type);
    if(audio_cb && audio_cb->cb_aud_stop_ind)
    {
        audio_cb->cb_aud_stop_ind(audio_type, AUD_ERROR_NO);
    }
    return AUD_ERROR_NO;
}

static uint16_t app_mgr_call_msg_handle(uint16_t aud_msg_id, uint16_t len,
                                         uint8_t *msg_data)
{
    if(call_mgr_env == NULL)
    {
        return 1;
    }

    switch(aud_msg_id)
    {
        case AUD_MSG_RCV_DATA_IND:
            app_mgr_call_receive(len, msg_data);
            break;
        case AUD_MSG_PLAY_DATA_IND:
        {
            aud_call_play_ind_t *ind = (aud_call_play_ind_t *)msg_data;

            if((len < sizeof(*ind)) ||
               (ind->generation != call_mgr_env->generation) ||
               !call_mgr_env->playing)
            {
                break;
            }
            app_mgr_call_play_next();
            return 0;
        }
        default:
            break;
    }
    return 1;
}

uint16_t audio_mgr_get_call_svr(audio_service_t *call_svr, uint8_t audio_type)
{
    if(call_svr == NULL)
    {
        return AUD_ERROR_PARAM_NULL;
    }

    memset(call_svr, 0, sizeof(*call_svr));
    switch(audio_type)
    {
        case AUD_TYPE_CVSD:
            call_svr->aud_start = app_mgr_cvsd_start;
            break;
        case AUD_TYPE_MSBC:
            call_svr->aud_start = app_mgr_msbc_start;
            break;
        case AUD_TYPE_TONE:
            call_svr->aud_start = app_mgr_ring_start;
            break;
        default:
            return AUD_ERROR_TYPE_NOT_SUPPORT;
    }

    call_svr->aud_stop = app_mgr_call_stop;
    call_svr->aud_msg_handle = app_mgr_call_msg_handle;
    return AUD_ERROR_NO;
}
