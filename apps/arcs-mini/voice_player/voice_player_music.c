#include <stdio.h>
#include <string.h>
#include <sys/time.h>
#include "FreeRTOS.h"
#include "task.h"
#include "queue.h"

#define TAG "voice_player_music"
#include "lisa_log.h"
#include "sysheap.h"

#include "app_player.h"
#include "voice_msg.h"
#include "voice_music_list.h"
#include "voice_player_comm.h"
#if CONFIG_LSFS
#include "lsfs.h"
#endif
#include "voice_intent_mgr.h"
#include "voice_intent/voice_intent_music.h"

#include "voice_player_music.h"
#include "miniapp.h"
#include "miniapp_audio.h"
#include "lsc.h"
#include "netease_music_state.h"
#include "cJSON.h"

/*
 * MUSIC 播放模块：集中管理音乐播放器的初始化、URL 播放、事件处理与播放控制。
 * voice_player_comm 只负责创建底层播放器实例和公共音频平台。
 */

/* ==================== 私有配置 ==================== */

#define ONLINE_TRACK_MAX 50
#define VOICE_PLAYER_SD_URL_PREFIX "/SD:/"

static uint64_t s_netease_start_log_ms;
static uint64_t s_netease_play_started_ms;
static uint64_t s_netease_play_accum_ms;
static bool s_netease_start_recorded;
static bool s_netease_manual_transition;
static uint32_t s_netease_bitrate = 320;
static uint8_t s_netease_audition;
static uint32_t s_netease_audition_start;
static uint32_t s_netease_audition_end;
static uint32_t s_music_generation;
static bool s_music_play_failed;

void voice_player_music_cancel_deferred(void)
{
    __atomic_add_fetch(&s_music_generation, 1, __ATOMIC_SEQ_CST);
}

static uint64_t netease_now_ms(void)
{
    struct timeval tv;
    gettimeofday(&tv, NULL);
    return (uint64_t)tv.tv_sec * 1000ULL + (uint64_t)tv.tv_usec / 1000ULL;
}

static uint32_t netease_level_bitrate(const char *level)
{
    if (!level) return 320;
    if (!strcmp(level, "standard")) return 128;
    if (!strcmp(level, "higher")) return 192;
    if (!strcmp(level, "exhigh")) return 320;
    if (!strcmp(level, "lossless")) return 999;
    if (!strcmp(level, "hires")) return 1999;
    return 320;
}

static cJSON *netease_find_audio_url(cJSON *node)
{
    if (!node) return NULL;
    if (cJSON_IsObject(node)) {
        const char *keys[] = {"url", "playUrl", "audioUrl", "play_url"};
        for (unsigned i = 0; i < sizeof(keys) / sizeof(keys[0]); ++i) {
            cJSON *item = cJSON_GetObjectItemCaseSensitive(node, keys[i]);
            if (cJSON_IsString(item) && item->valuestring[0]) return item;
        }
        const char *children[] = {"data", "result", "audio", "song"};
        for (unsigned i = 0; i < sizeof(children) / sizeof(children[0]); ++i) {
            cJSON *item = cJSON_GetObjectItemCaseSensitive(node, children[i]);
            cJSON *found = netease_find_audio_url(item);
            if (found) return found;
        }
    } else if (cJSON_IsArray(node)) {
        cJSON *item = NULL;
        cJSON_ArrayForEach(item, node) {
            cJSON *found = netease_find_audio_url(item);
            if (found) return found;
        }
    }
    return NULL;
}

/* Queue owns each JSON tree snapshot after a successful nonblocking send.
 * Printing large numeric timestamps invokes libc floating-point scanning;
 * serialization must also stay off the small music callback stack. */
static QueueHandle_t s_netease_record_queue;

static void netease_record_worker(void *arg)
{
    (void)arg;
    cJSON *biz;
    for (;;) {
        if (xQueueReceive(s_netease_record_queue, &biz, portMAX_DELAY) != pdPASS)
            continue;
        char *encoded = cJSON_PrintUnformatted(biz);
        cJSON_Delete(biz);
        if (!encoded) {
            LOGW("netease record serialization failed");
            continue;
        }
        char response[256] = {0};
        int ret = netease_music_get_json("/openapi/music/basic/play/data/record",
                                        encoded, response, sizeof(response));
        if (ret != 0) LOGW("netease record upload failed: %d", ret);
        cJSON_free(encoded);
    }
}

static int netease_record_init(void)
{
    if (s_netease_record_queue) return 0;
    s_netease_record_queue = xQueueCreate(8, sizeof(cJSON *));
    if (!s_netease_record_queue) return -1;
    if (xTaskCreate(netease_record_worker, "netease.record", 8192,
                    NULL, 3, NULL) != pdPASS) {
        vQueueDelete(s_netease_record_queue);
        s_netease_record_queue = NULL;
        return -1;
    }
    return 0;
}

static void netease_record(const music_item_t *track, const char *action,
                           const char *end, double seconds)
{
    if (!track || track->m_source != 1 || !track->mid[0] || !s_netease_record_queue) return;
    cJSON *biz = cJSON_CreateObject();
    if (!biz) return;
    cJSON_AddStringToObject(biz, "id", track->mid);
    cJSON_AddStringToObject(biz, "action", action);
    cJSON_AddNumberToObject(biz, "bitrate", s_netease_bitrate);
    cJSON_AddNumberToObject(biz, "file", 4);
    cJSON_AddStringToObject(biz, "type", "song");
    cJSON_AddNumberToObject(biz, "startLogTime", (double)s_netease_start_log_ms);
    if (track->m_alg[0]) cJSON_AddStringToObject(biz, "alg", track->m_alg);
    if (s_netease_audition) {
        cJSON_AddNumberToObject(biz, "isAudition", 1);
        cJSON_AddNumberToObject(biz, "auditionStart", s_netease_audition_start);
        cJSON_AddNumberToObject(biz, "auditionEnd", s_netease_audition_end);
    }
    if (!strcmp(action, "play")) {
        cJSON_AddNumberToObject(biz, "time", seconds);
        cJSON_AddStringToObject(biz, "end", end ? end : "playend");
    }
    /* All metadata is captured now; a later track must not alter this record.
     * Analytics congestion must never block decoder/focus callbacks. */
    if (xQueueSend(s_netease_record_queue, &biz, 0) != pdPASS) {
        LOGW("netease record queue full, dropping record");
        cJSON_Delete(biz);
    }
}

/* ==================== 内部工具：本地文件检查 ==================== */

static bool voice_player_music_url_is_sd_file(const char *url)
{
    return url != NULL &&
           strncmp(url, VOICE_PLAYER_SD_URL_PREFIX,
                   sizeof(VOICE_PLAYER_SD_URL_PREFIX) - 1) == 0;
}

/* SD 卡可能在歌单生成后被拔出，真正播放前再确认文件仍然可访问。 */
static int voice_player_music_check_sd_file(const char *url)
{
    if (!voice_player_music_url_is_sd_file(url)) {
        return APP_PLAYER_OK;
    }

#if CONFIG_LSFS
    struct lsfs_dirent file_info = {0};
    int ret = lsfs_stat(url, &file_info);

    if (ret != 0) {
        LOGW("Music SD file stat failed: url=%s ret=%d", url, ret);
        return APP_PLAYER_ERR_IO;
    }
    if (file_info.type != LSFS_DIR_ENTRY_FILE) {
        LOGW("Music SD path is not file: url=%s type=%d", url, file_info.type);
        return APP_PLAYER_ERR_INVALID_PARAM;
    }
    return APP_PLAYER_OK;
#else
    LOGW("Music SD file check unsupported: url=%s", url);
    return APP_PLAYER_ERR_NOT_SUPPORTED;
#endif
}

/* 仅本地 SD 曲目需要通知上层刷新拔卡/文件失效状态。 */
static void voice_player_music_notify_sd_play_failed(const char *url)
{
    if (voice_player_music_url_is_sd_file(url)) {
        voice_msg_pub(VOICE_MSG_APP_SD_MUSIC_PLAY_FAILED, NULL, 0);
    }
}

/* ==================== 内部工具：intent 管理 ==================== */

/* 从头开始播放新歌单时重建 MUSIC intent，保证音乐成为当前后台播放意图。 */
static void voice_player_music_restart_intent(void)
{
    if (voice_intent_contains(INTENT_MUSIC)) {
        voice_intent_pop(INTENT_MUSIC);
    }
    if (voice_intent_contains(INTENT_VOICE_SESSION)) {
        LOGI("force finish voice session before music playback");
        voice_intent_pop(INTENT_VOICE_SESSION);
    }
    voice_intent_music_set_user_paused(false);
    voice_intent_push(INTENT_MUSIC);
}

/* ==================== 内部工具：曲目信息与播放 ==================== */

/* 通知 UI 更新当前歌曲名；name 为空时清空显示。 */
void voice_player_music_publish_info(const char *name, const char *url)
{
    if (name != NULL && name[0] != '\0') {
        voice_msg_music_info_t info = {
            .source = voice_player_music_url_is_sd_file(url) ?
                      VOICE_MSG_MUSIC_SOURCE_TF_CARD :
                      VOICE_MSG_MUSIC_SOURCE_ONLINE,
        };

        snprintf(info.name, sizeof(info.name), "%s", name);
        voice_msg_pub(VOICE_MSG_CLOUD_MUSIC_NAME, &info, sizeof(info));
    } else {
        voice_msg_pub(VOICE_MSG_CLOUD_MUSIC_NAME, NULL, 0);
    }
}

typedef struct {
    uint32_t generation;
    unsigned remaining;
} music_skip_request_t;

static void voice_player_music_play_attempt(const music_item_t *track, unsigned remaining);

/* A failed replacement must not leave the previous decoder available for resume.
 * Ignore a late PLAYING notification until a new play attempt reaches the player. */
static void voice_player_music_fail_attempt(void)
{
    s_music_play_failed = true;
    voice_player_music_cancel_deferred();
    if (voice_intent_contains(INTENT_MUSIC)) {
        voice_intent_pop(INTENT_MUSIC);
    } else {
        app_player_stop(music_player);
    }
    voice_player_music_publish_info(NULL, NULL);
    voice_msg_pub(VOICE_MSG_PLAYER_MUSIC_STOPPED, NULL, 0);
}

static void voice_player_music_skip_unavailable(void *data, uint32_t len)
{
    if (!data || len != sizeof(music_skip_request_t)) return;
    const music_skip_request_t *request = data;
    if (request->generation != __atomic_load_n(&s_music_generation, __ATOMIC_SEQ_CST) ||
        miniapp_is_active() || !voice_intent_contains(INTENT_MUSIC)) return;
    voice_player_music_cancel_deferred();
    music_item_t next;
    if (request->remaining && voice_music_list_get_next(&next) == 0) {
        voice_player_music_play_attempt(&next, request->remaining);
    } else {
        voice_player_music_publish_info(NULL, NULL);
        voice_msg_pub(VOICE_MSG_PLAYER_MUSIC_STOPPED, NULL, 0);
    }
}

/* Each attempt runs separately on voice.ebus with a bounded playlist budget. */
void voice_player_music_play_track(const music_item_t *track)
{
    if (!track) return;
    voice_player_music_cancel_deferred();
    int count = voice_music_list_count();
    if (count < 1 || voice_music_list_get_mode() == MUSIC_MODE_REPEAT_ONE) count = 1;
    if (count > ONLINE_TRACK_MAX) count = ONLINE_TRACK_MAX;
    voice_player_music_play_attempt(track, (unsigned)count);
}

/* 播放指定曲目，播放成功后同步 UI 歌曲名。 */
static void voice_player_music_play_attempt(const music_item_t *track, unsigned remaining)
{
    if (track == NULL) {
        return;
    }

    char resolved_url[AUIDO_OUT_URL_LEN] = {0};
    music_item_t playback = *track;
    const char *url = track->m_url;
    if (track->m_source == 1 && url[0] == '\0') {
        char response[2048] = {0};
        cJSON *root = NULL, *data = NULL, *audio = NULL;
        cJSON *params = cJSON_CreateObject();
        if (!params) {
            voice_player_music_fail_attempt();
            return;
        }
        cJSON_AddStringToObject(params, "songId", track->mid);
        char *biz = cJSON_PrintUnformatted(params);
        cJSON_Delete(params);
        if (!biz) {
            voice_player_music_fail_attempt();
            return;
        }
        int request_result = netease_music_get_json("/openapi/music/basic/song/playurl/get/v2", biz,
                                                    response, sizeof(response));
        cJSON_free(biz);
        bool unavailable = false;
        int unavailable_code = 0;
        if (request_result == 0) {
            root = cJSON_Parse(response);
            data = root ? cJSON_GetObjectItem(root, "data") : NULL;
            cJSON *result_code = root ? cJSON_GetObjectItem(root, "code") : NULL;
            if (!cJSON_IsNumber(result_code) && data)
                result_code = cJSON_GetObjectItem(data, "code");
            unavailable = cJSON_IsNumber(result_code) &&
                          (result_code->valueint == 10003 || result_code->valueint == 10004);
            if (unavailable) unavailable_code = result_code->valueint;
            cJSON *meta = data;
            if (data && cJSON_IsArray(data)) meta = cJSON_GetArrayItem(data, 0);
            audio = netease_find_audio_url(root);
            cJSON *level = meta ? cJSON_GetObjectItem(meta, "level") : NULL;
            cJSON *free_trail = meta ? cJSON_GetObjectItem(meta, "freeTrail") : NULL;
            if (cJSON_IsString(audio) && audio->valuestring[0] &&
                strlen(audio->valuestring) < sizeof(resolved_url)) {
                snprintf(resolved_url, sizeof(resolved_url), "%s", audio->valuestring);
                url = resolved_url;
            }
            if (cJSON_IsString(level)) s_netease_bitrate = netease_level_bitrate(level->valuestring);
            if (free_trail && cJSON_IsObject(free_trail)) {
                cJSON *start = cJSON_GetObjectItem(free_trail, "start");
                cJSON *end = cJSON_GetObjectItem(free_trail, "end");
                if (cJSON_IsNumber(start) && cJSON_IsNumber(end)) {
                    s_netease_audition = 1;
                    s_netease_audition_start = (uint32_t)start->valuedouble;
                    s_netease_audition_end = (uint32_t)end->valuedouble;
                }
            }
            cJSON_Delete(root);
            if (unavailable) {
                music_skip_request_t request = {
                    .generation = __atomic_load_n(&s_music_generation, __ATOMIC_SEQ_CST),
                    .remaining = remaining > 0 ? remaining - 1 : 0,
                };
                LOGW("netease track unavailable (%d), skip %s",
                     unavailable_code, track->mid);
                if (!request.remaining ||
                    voice_invoke(voice_player_music_skip_unavailable, &request, sizeof(request)) != 0) {
                    voice_player_music_publish_info(NULL, NULL);
                    voice_msg_pub(VOICE_MSG_PLAYER_MUSIC_STOPPED, NULL, 0);
                }
                return;
            }
            if (url == track->m_url) {
                LOGW("netease play URL response has no audio URL for %s", track->mid);
                voice_player_music_fail_attempt();
                return;
            }
        } else {
            LOGW("netease play URL request failed for %s", track->mid);
            voice_player_music_fail_attempt();
            return;
        }
    }
    s_music_play_failed = false;
    if (voice_player_play_music_url(url) != APP_PLAYER_OK) {
        voice_player_music_fail_attempt();
        return;
    }
    if (playback.m_name[0] != '\0') {
        voice_player_music_publish_info(playback.m_name, url);
    }
}

/* ==================== 播放器回调 ==================== */

/* 将底层 MUSIC 播放事件转换为自动切歌、UI 名称和 intent 消息。 */
static void voice_player_music_current_event(app_player_t *player,
                                     app_player_event_t event,
                                     void *user_data)
{
    (void)player;
    (void)user_data;

    switch (event) {
    case APP_PLAYER_EVENT_PREPARED:
        LOGI("[MUSIC] Player prepared");
        break;
    case APP_PLAYER_EVENT_PLAYING: {
        if (s_music_play_failed) break;
        music_item_t curr_track;

        LOGI("[MUSIC] Player playing");
        uint64_t now_ms = netease_now_ms();
        if (!s_netease_start_recorded) {
            s_netease_start_log_ms = now_ms;
            s_netease_start_recorded = true;
        }
        s_netease_play_started_ms = now_ms;
        s_netease_bitrate = 320;
        s_netease_audition = 0;
        s_netease_audition_start = 0;
        s_netease_audition_end = 0;
        if (voice_music_list_peek_current(&curr_track) == 0) {
            s_netease_audition = curr_track.m_is_audition;
            s_netease_audition_start = curr_track.m_audition_start;
            s_netease_audition_end = curr_track.m_audition_end;
            netease_record(&curr_track, "startplay", NULL, 0.0);
            if (curr_track.m_name[0] != '\0') {
                voice_player_music_publish_info(curr_track.m_name, curr_track.m_url);
            }
        }
        voice_msg_pub(VOICE_MSG_PLAYER_MUSIC_PLAYING, NULL, 0);
        break;
    }
    case APP_PLAYER_EVENT_PAUSED:
        LOGI("[MUSIC] Player paused");
        if (s_netease_play_started_ms) {
            s_netease_play_accum_ms += netease_now_ms() - s_netease_play_started_ms;
            s_netease_play_started_ms = 0;
        }
        voice_msg_pub(VOICE_MSG_PLAYER_MUSIC_STOPPED, NULL, 0);
        break;
    case APP_PLAYER_EVENT_COMPLETED: {
        music_item_t next_track;

        music_item_t curr_track;
        if (voice_music_list_peek_current(&curr_track) == 0) {
            uint64_t now = netease_now_ms();
            double seconds = (double)(s_netease_play_accum_ms +
                                      (s_netease_play_started_ms ? now - s_netease_play_started_ms : 0)) / 1000.0;
            netease_record(&curr_track, "play", "playend", seconds);
            s_netease_start_recorded = false;
            s_netease_play_started_ms = 0;
            s_netease_play_accum_ms = 0;
        }

        LOGI("[MUSIC] Player completed");
        if (voice_music_list_get_next(&next_track) == 0) {
            LOGI("Auto-advancing to next track");
            voice_player_music_play_track(&next_track);
        } else {
            LOGI("Playlist completed");
            voice_player_music_publish_info(NULL, NULL);
            voice_msg_pub(VOICE_MSG_PLAYER_MUSIC_STOPPED, NULL, 0);
        }
        break;
    }
    case APP_PLAYER_EVENT_ERROR: {
        music_item_t curr_track;
        music_item_t next_track;

        LOGE("[MUSIC] Player error");
        if (voice_music_list_peek_current(&curr_track) == 0) {
            uint64_t now = netease_now_ms();
            double seconds = (double)(s_netease_play_accum_ms +
                                      (s_netease_play_started_ms ? now - s_netease_play_started_ms : 0)) / 1000.0;
            netease_record(&curr_track, "play", "exception", seconds);
            s_netease_start_recorded = false;
            s_netease_play_started_ms = 0;
            s_netease_play_accum_ms = 0;
            voice_player_music_notify_sd_play_failed(curr_track.m_url);
        }
        if (voice_music_list_get_next(&next_track) == 0) {
            LOGI("Error occurred, trying next track");
            voice_player_music_play_track(&next_track);
        } else {
            voice_player_music_publish_info(NULL, NULL);
            voice_msg_pub(VOICE_MSG_PLAYER_MUSIC_STOPPED, NULL, 0);
        }
        break;
    }
    case APP_PLAYER_EVENT_STOPPED:
        LOGI("[MUSIC] Player stopped");
        {
            music_item_t curr_track;
            if (voice_music_list_peek_current(&curr_track) == 0 &&
                !s_netease_manual_transition && !s_music_play_failed) {
                uint64_t now = netease_now_ms();
                double seconds = (double)(s_netease_play_accum_ms +
                                          (s_netease_play_started_ms ? now - s_netease_play_started_ms : 0)) / 1000.0;
                netease_record(&curr_track, "play", "interrupt", seconds);
            }
            s_netease_manual_transition = false;
        }
        voice_msg_pub(VOICE_MSG_PLAYER_MUSIC_STOPPED, NULL, 0);
        break;
    default:
        break;
    }
}

typedef struct {
    uint32_t generation;
    app_player_event_t event;
} music_deferred_event_t;

static void voice_player_music_deferred_event(void *data, uint32_t len)
{
    if (len != sizeof(music_deferred_event_t)) return;
    music_deferred_event_t *request = data;
    if (request->generation != __atomic_load_n(&s_music_generation, __ATOMIC_SEQ_CST) ||
        miniapp_is_active() || !voice_intent_contains(INTENT_MUSIC)) {
        LOGI("discard stale music advancement");
        return;
    }
    /* Consume once. Playlist mutation and URL resolution run on voice.ebus,
     * serialized with user controls, rather than the 8 KB decoder callback. */
    voice_player_music_cancel_deferred();
    voice_player_music_current_event(music_player, request->event, NULL);
}

static void voice_player_music_dispatch_event(app_player_t *player,
                                             app_player_event_t event,
                                             void *user_data)
{
    if (event == APP_PLAYER_EVENT_COMPLETED || event == APP_PLAYER_EVENT_ERROR) {
        music_deferred_event_t request = {
            .generation = __atomic_load_n(&s_music_generation, __ATOMIC_SEQ_CST),
            .event = event,
        };
        if (voice_invoke(voice_player_music_deferred_event, &request, sizeof(request)) != 0)
            LOGE("failed to queue music advancement");
        return;
    }
    voice_player_music_current_event(player, event, user_data);
}

static void voice_player_music_event(app_player_t *player,
                                     app_player_event_t event,
                                     void *user_data)
{
    if (miniapp_audio_event(player, event) || miniapp_is_active()) {
        return;
    }
    /* Validate the decoder request before enqueueing; generation validates
     * deferred terminal events again when the bus consumes them. */
    (void)app_player_handle_current_callback(player, event, voice_player_music_dispatch_event, user_data);
}

/* app_player 按平台焦点策略自动 pause/stop；这里只拦截 tone 结束后的过早恢复，
 * 等待后续 TTS/session 流程通过 MUSIC intent 决定恢复时机。 */
static bool voice_player_music_focus_changed(app_player_t *player,
                                             app_player_focus_state_t state,
                                             app_player_t *by_which,
                                             void *user_data)
{
    (void)player;
    (void)user_data;

    switch (state) {
    case APP_PLAYER_FOCUS_FOREGROUND:
        if (miniapp_is_active()) return true;
        LOGI("[MUSIC] Got FOREGROUND focus (by player %p)", by_which);
        /* A play request made while another player owns focus is kept as a
         * pending URL while the music player is not active.  Let app_player's
         * default focus policy consume that URL when focus returns.  Keep the
         * PAUSED path under the intent-controlled delayed resume policy. */
        app_player_state_t player_state;
        if (app_player_try_get_state(player, &player_state) != APP_PLAYER_OK) {
            /* An active play/event consumer owns the transition. Do not block
             * the decoder's focus callback behind its operation lock. */
            return true;
        }
        if (player_state != APP_PLAYER_STATE_PLAYING &&
            player_state != APP_PLAYER_STATE_PAUSED) {
            LOGI("[MUSIC] Focus acquired with pending play, use default resume policy");
            return false;
        }
        /* Music intent owns resume timing while a higher-priority intent is
         * still on top.  A cloud TTS URL can arrive after that session has
         * already been popped; in that case no MUSIC on_resumed hook will be
         * generated, so let the focus bridge recover the paused player here.
         * Keep explicit user pause authoritative. */
        if (player_state == APP_PLAYER_STATE_PAUSED &&
            voice_intent_top() == INTENT_MUSIC &&
            !voice_intent_music_is_user_paused() &&
            by_which != player) {
            LOGI("[MUSIC] Focus acquired with MUSIC on top, use default resume policy");
            return false;
        }
        LOGI("[MUSIC] Focus acquired, waiting for intent resume policy");
        return true;
    case APP_PLAYER_FOCUS_BACKGROUND:
        LOGI("[MUSIC] Moved to BACKGROUND (by player %p)", by_which);
        break;
    case APP_PLAYER_FOCUS_NONE:
        LOGI("[MUSIC] Lost focus (by player %p)", by_which);
        break;
    }

    return false;
}

/* 将云端下发的 audio item 转成内部 music_item_t。 */
static void voice_player_music_fill_track(music_item_t *track,
                                          const struct voice_msg_audio_item *item)
{
    memcpy(track->mid, item->id, sizeof(item->id));
    memcpy(track->m_name, item->name, sizeof(item->name));
    memcpy(track->m_alg, item->alg, sizeof(track->m_alg));
    track->m_source = item->source;
    track->m_is_audition = item->is_audition;
    track->m_audition_start = item->audition_start;
    track->m_audition_end = item->audition_end;

    /* play_audio_link 链路会预填充 url，直接复制即可跳过 URL 解析。 */
    if (item->url[0] != '\0') {
        memcpy(track->m_url, item->url, sizeof(item->url));
    }
}

/* ==================== EBUS 回调：云端歌单 ==================== */

/* 云端歌曲列表到达（MCP kuwo / audio_url 等工具）。
 * 替换当前在线歌单为收到的曲目，从头开始播放，并通知 UI 显示第一首歌名。 */
static void voice_player_music_audio_item(void *unused, uint32_t msg_id,
                                          void *data, uint32_t len,
                                          void *user_data)
{
    if (miniapp_is_active()) return;
    struct voice_msg_audio_items *msg_items = (struct voice_msg_audio_items *)data;
    int count;
    int track_index = 0;
    music_item_t *tracks;
    char first_track_name[AUIDO_OUT_NAME_LEN] = {0};

    (void)unused;
    (void)msg_id;
    (void)len;
    (void)user_data;

    if (msg_items == NULL || msg_items->cnt == 0) {
        LOGE("Invalid data");
        return;
    }
    voice_player_music_cancel_deferred();

    count = (msg_items->cnt > ONLINE_TRACK_MAX) ? ONLINE_TRACK_MAX : (int)msg_items->cnt;

    tracks = lisa_mem_alloc(count * sizeof(music_item_t));
    if (tracks == NULL) {
        LOGE("Failed to alloc tracks");
        return;
    }
    memset(tracks, 0, count * sizeof(music_item_t));

    for (int i = 0; i < count; i++) {
        voice_player_music_fill_track(&tracks[track_index], &msg_items->items[i]);
        track_index++;
    }

    LOGI("Cloud music list received: total=%d", count);

    if (tracks[0].m_name[0] != '\0') {
        strncpy(first_track_name, tracks[0].m_name, sizeof(first_track_name) - 1);
    }

    if (voice_music_list_set(MUSIC_LIST_ONLINE, tracks, track_index) != 0) {
        LOGE("Failed to set online music list");
        lisa_mem_free(tracks);
        return;
    }
    voice_music_list_set_active(MUSIC_LIST_ONLINE);
    voice_music_list_set_current_index(0);
    voice_player_music_publish_info(first_track_name, tracks[0].m_url);
    lisa_mem_free(tracks);
    voice_player_music_restart_intent();
}

/* ==================== EBUS 回调：播放控制 ==================== */

/* 用户主动播放控制（MCP ls.playback_control 工具驱动）。
 *
 * PLAY/PAUSE 只改变播放状态，不改变 MUSIC intent（仍在栈上）。
 * PAUSE 通过 user_paused 标记阻止后续自动 resume。
 * NEXT/PREVIOUS/REPLAY 切换曲目，同时清除 user_paused。
 * STOP 直接 pop MUSIC，让 intent on_exit 停止播放器。 */
static void voice_player_music_play_control(void *unused, uint32_t msg_id,
                                            void *data, uint32_t len,
                                            void *user_data)
{
    if (miniapp_is_active() && msg_id != VOICE_MSG_PLAY_CONTROL_STOP) return;
    (void)unused;
    (void)data;
    (void)len;
    (void)user_data;

    voice_player_music_cancel_deferred();
    switch (msg_id) {
    case VOICE_MSG_PLAY_CONTROL_PLAY:
        if (s_music_play_failed) break;
        voice_intent_music_set_user_paused(false);
        if (app_player_get_state(music_player) == APP_PLAYER_STATE_PLAYING) {
            LOGI("[MUSIC] Play control: already playing, skip resume");
            break;
        }
        app_player_resume(music_player);
        break;
    case VOICE_MSG_PLAY_CONTROL_PAUSE:
        voice_intent_music_set_user_paused(true);
        app_player_pause(music_player);
        voice_player_music_publish_info(NULL, NULL);
        break;
    case VOICE_MSG_PLAY_CONTROL_NEXT: {
        music_item_t next_track;
        voice_intent_music_set_user_paused(false);
        music_item_t curr_track;
        bool have_current = voice_music_list_get_current(&curr_track) == 0;
        if (voice_music_list_get_next(&next_track) == 0) {
            if (have_current && !s_music_play_failed) {
                uint64_t now = netease_now_ms();
                double seconds = (double)(s_netease_play_accum_ms +
                                          (s_netease_play_started_ms ? now - s_netease_play_started_ms : 0)) / 1000.0;
                netease_record(&curr_track, "play", "ui", seconds);
                s_netease_manual_transition = true;
                s_netease_start_recorded = false;
                s_netease_play_started_ms = 0;
                s_netease_play_accum_ms = 0;
            }
            voice_player_music_play_track(&next_track);
        }
    } break;
    case VOICE_MSG_PLAY_CONTROL_PREVIOUS: {
        music_item_t prev_track;
        voice_intent_music_set_user_paused(false);
        music_item_t curr_track;
        bool have_current = voice_music_list_get_current(&curr_track) == 0;
        if (voice_music_list_get_prev(&prev_track) == 0) {
            if (have_current && !s_music_play_failed) {
                uint64_t now = netease_now_ms();
                double seconds = (double)(s_netease_play_accum_ms +
                                          (s_netease_play_started_ms ? now - s_netease_play_started_ms : 0)) / 1000.0;
                netease_record(&curr_track, "play", "ui", seconds);
                s_netease_manual_transition = true;
                s_netease_start_recorded = false;
                s_netease_play_started_ms = 0;
                s_netease_play_accum_ms = 0;
            }
            voice_player_music_play_track(&prev_track);
        }
    } break;
    case VOICE_MSG_PLAY_CONTROL_REPLAY: {
        music_item_t curr_track;
        voice_intent_music_set_user_paused(false);
        if (voice_music_list_get_current(&curr_track) == 0) {
            voice_player_music_play_track(&curr_track);
        }
    } break;
    case VOICE_MSG_PLAY_CONTROL_STOP:
        if (voice_intent_contains(INTENT_MUSIC)) {
            voice_player_music_publish_info(NULL, NULL);
            voice_intent_pop(INTENT_MUSIC);
        }
        break;
    default:
        break;
    }
}

/* ==================== 对外 API ==================== */

int voice_player_play_music_url(const char *url)
{
    if (miniapp_is_active()) return APP_PLAYER_ERR_INVALID_PARAM;
    int ret;

    if (music_player == NULL || url == NULL || url[0] == '\0') {
        LOGW("Music play rejected: player=%p url=%p",
             (void *)music_player, (const void *)url);
        return APP_PLAYER_ERR_INVALID_PARAM;
    }
    voice_player_music_cancel_deferred();

    ret = voice_player_music_check_sd_file(url);
    if (ret != APP_PLAYER_OK) {
        voice_player_music_notify_sd_play_failed(url);
        return ret;
    }

    ret = app_player_play(music_player, url);
    if (ret != APP_PLAYER_OK) {
        if (voice_player_music_url_is_sd_file(url)) {
            LOGW("Music SD play failed: url=%s ret=%d", url, ret);
        }
        voice_player_music_notify_sd_play_failed(url);
    }

    return ret;
}

int voice_player_music_init(void)
{
    int ret = 0;

    if (music_player == NULL) {
        LOGE("music player is not ready");
        return -1;
    }
    if (voice_music_list_init() != 0) {
        LOGE("music list init failed");
        return -1;
    }
    if (netease_record_init() != 0) {
        LOGE("netease record worker initialization failed");
        return -1;
    }
    app_player_set_http_prefetch(music_player, true);
    if (app_player_register_callback(music_player,
                                     voice_player_music_event,
                                     NULL) != APP_PLAYER_OK) {
        LOGE("music player event callback registration failed");
        return -1;
    }
    if (app_player_register_focus_cb(music_player,
                                     voice_player_music_focus_changed,
                                     NULL) != APP_PLAYER_OK) {
        LOGE("music player focus callback registration failed");
        return -1;
    }

    ret |= voice_msg_sub(VOICE_MSG_CLOUD_AUDIO_ITEM, voice_player_music_audio_item, NULL);
    ret |= voice_msg_sub(VOICE_MSG_PLAY_CONTROL_PLAY, voice_player_music_play_control, NULL);
    ret |= voice_msg_sub(VOICE_MSG_PLAY_CONTROL_PAUSE, voice_player_music_play_control, NULL);
    ret |= voice_msg_sub(VOICE_MSG_PLAY_CONTROL_NEXT, voice_player_music_play_control, NULL);
    ret |= voice_msg_sub(VOICE_MSG_PLAY_CONTROL_PREVIOUS, voice_player_music_play_control, NULL);
    ret |= voice_msg_sub(VOICE_MSG_PLAY_CONTROL_REPLAY, voice_player_music_play_control, NULL);
    ret |= voice_msg_sub(VOICE_MSG_PLAY_CONTROL_STOP, voice_player_music_play_control, NULL);

    return ret == 0 ? 0 : -1;
}
