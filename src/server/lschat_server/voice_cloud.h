#ifndef __LS_VOICE_SERVER_H__
#define __LS_VOICE_SERVER_H__

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
    VOICE_CLOUD_STATE_CONNECTED = 0,
    VOICE_CLOUD_STATE_CONNECTING,
    VOICE_CLOUD_STATE_NO_NETWORK,
    VOICE_CLOUD_STATE_NO_INTERNET,
    VOICE_CLOUD_STATE_TOKEN_FAILED,
    VOICE_CLOUD_STATE_CONNECT_FAILED,
} voice_cloud_state_t;

struct voice_cloud_chat_config {
    uint8_t full_duplex;
    /* 单工/半双工仅将唤醒应答音播完后的麦克风音频写入 FIFO。
     * started 可先到；上传需同时满足应答音结束和 started 已收到。 */
    uint8_t wait_wakeup_tone;
    /* Keep an in-flight photo-result TTS timeline while starting silent barge-in. */
    uint8_t preserve_tts_timeline;
    uint32_t timeout_ms; /* full_duplex timeout */
    uint8_t oneshot;
    char **words;
    uint32_t words_cnt;
};

struct voice_cloud_connect_config {
    char *pid;
    char *sid;
    char *did;
    uint8_t auto_reconn;
    uint32_t reconn_interval_ms;
    uint8_t device_mode;
    char *host;
    char *host_staging;
    char *host_integration;
    char *token_url;
    char *token_url_staging;
    char *token_url_integration;
    char *music_active_url;
    char *music_tranlink_url;
    char *port;
    char *scheme;
};

int voice_cloud_connect(struct voice_cloud_connect_config *config);
int voice_cloud_disconnect(void);
/* 立即受理本地录音会话，异步处理网络启动、应答和错误。
 * 若配置了等待唤醒应答语，则仅接收应答语结束后的 PCM；
 * 云端应答到达前，音频暂存在 FIFO 中。 */
int voice_cloud_chat_start(struct voice_cloud_chat_config *config);
/* 立即停止接收本地录音，并将云端取消请求加入待处理队列。 */
int voice_cloud_chat_stop(void);
int voice_cloud_chat_stop_local(void);
int voice_cloud_report_reply_interrupted(uint32_t playback_position_ms);
int voice_cloud_chat_send_audio(uint8_t *data, int len);
int voice_cloud_image_recognition(uint8_t *jpg_image, uint32_t len);
void voice_cloud_image_recognition_drop_pending_result(void);
void voice_cloud_tts_text_cancel(void);
int voice_cloud_audio_recognition_start(void);
int voice_cloud_audio_recognition_stop(void);
int voice_cloud_upload_audio_pause(void);
int voice_cloud_upload_audio_resume(void);
int voice_cloud_upload_jpeg_img(const uint8_t *jpeg_data, size_t jpeg_size, char **url_out);
void voice_cloud_jpeg_img_url_free(void *url);
int voice_cloud_tts_synth(const char *txt);
int voice_cloud_tts_cancel(void);
int voice_cloud_is_connected(void);
voice_cloud_state_t voice_cloud_get_state(void);
int voice_cloud_is_device_unbound(void);
int voice_cloud_is_session_active(void);
/* 允许接收 PCM 时返回真；包括等待 started 的缓存阶段，不包括等待应答语阶段。 */
int voice_cloud_is_uploading_audio(void);
/* 启用或暂停云端 WebSocket 心跳保活（语音交互期间可暂停以减少 Wi-Fi 带宽竞争）。 */
int voice_cloud_set_ws_heartbeat_enabled(bool enabled);
#endif
