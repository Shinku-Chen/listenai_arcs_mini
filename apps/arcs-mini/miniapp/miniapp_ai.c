#include "miniapp_ai.h"
#include "miniapp.h"
#include "miniapp_asr.h"

#include "lauxlib.h"
#include "cJSON.h"
#include "lisa_mem.h"
#include "sysheap.h"
#include "lsc.h"
#include "lsc_sessions_core.h"
#include "service_camera.h"
#include "../button/button_camera_preview.h"
#include "img_jpeg.h"
#include "esp_heap_caps.h"
#include "lv_img_net_loader.h"
#include "HTTPCUsr_api.h"
#include "lsfs.h"
#include "lisa_jpeg.h"
#include "lisa_log.h"
#include "lisa_kv.h"
#include "listen_system.h"
#include "lisa_thread.h"
#include "app_datas.h"
#include "mbedtls/base64.h"
#include <stdlib.h>
#include <limits.h>
#include <errno.h>
#include <string.h>
#include <stdbool.h>
#include <stdio.h>

#include "FreeRTOS.h"
#include "task.h"
#include "semphr.h"
#include "queue.h"

#define AI_MAX_JOBS 4
#define AI_TEXT_MAX 2048
#define AI_PROMPT_MAX 512
#define AI_RECORD_MAX_DURATION_MS 120000u
#define AI_ASR_MAX_INPUT_BYTES (1024u * 1024u)
#define AI_IMAGEGEN_MAX_URL_BYTES MINIAPP_HTTP_MAX_URL_BYTES

static bool ai_storage_unavailable(int rc)
{
    struct lsfs_statvfs st;
    if (lsfs_statvfs("/SD:", &st) != 0) return true;
    if (rc == -ENODEV || rc == -ENXIO) return true;
#ifdef ENOMEDIUM
    if (rc == -ENOMEDIUM) return true;
#endif
    return false;
}

static bool ai_valid_utf8(const char *text, size_t length)
{
    const unsigned char *p = (const unsigned char *)text;
    size_t i = 0;
    while (i < length) {
        unsigned char c = p[i++];
        if (!c) return false;
        if (c < 0x80) continue;
        if (c < 0xC2) return false;
        unsigned need = c < 0xE0 ? 1u : c < 0xF0 ? 2u : c < 0xF5 ? 3u : 0u;
        if (!need || i + need > length) return false;
        if ((need >= 1u && (p[i] & 0xC0) != 0x80) ||
            (need >= 2u && (p[i + 1u] & 0xC0) != 0x80) ||
            (need >= 3u && (p[i + 2u] & 0xC0) != 0x80)) return false;
        if ((c == 0xE0 && p[i] < 0xA0) || (c == 0xED && p[i] >= 0xA0) ||
            (c == 0xF0 && p[i] < 0x90) || (c == 0xF4 && p[i] >= 0x90)) return false;
        i += need;
    }
    return true;
}

static bool ai_now_ms(uint64_t *now_ms)
{
    struct timeval tv;
    if (!now_ms || !ls_sys_time_is_valid() || ls_sys_get_time(&tv) != 0) return false;
    *now_ms = (uint64_t)tv.tv_sec * 1000u + (uint64_t)tv.tv_usec / 1000u;
    return true;
}

static bool ai_expiry_min_valid(uint64_t expiry_ms)
{
    uint64_t now_ms = 0;
    return ai_now_ms(&now_ms) && expiry_ms >= now_ms + 60000u;
}

static bool ai_parse_expiry(const char *value, size_t length, bool relative,
                            bool milliseconds, uint64_t *expiry_ms)
{
    char text[32];
    if (!value || !length || length >= sizeof(text) || !expiry_ms) return false;
    memcpy(text, value, length); text[length] = '\0';
    char *tail = NULL;
    unsigned long long number = strtoull(text, &tail, 10);
    if (!tail || *tail || number == ULLONG_MAX) return false;
    if (!milliseconds && number > UINT64_MAX / 1000u) return false;
    uint64_t value_ms = milliseconds ? (uint64_t)number : (uint64_t)number * 1000u;
    if (relative) {
        uint64_t now_ms = 0;
        if (!ai_now_ms(&now_ms) || value_ms > UINT64_MAX - now_ms) return false;
        value_ms += now_ms;
    }
    *expiry_ms = value_ms;
    return ai_expiry_min_valid(value_ms);
}

/* Return true when the URL has no expiry metadata or its metadata is valid. */
static bool ai_imagegen_url_expiry(const char *url, uint64_t *expiry_ms, bool *known)
{
    if (!url || !expiry_ms || !known) return false;
    *expiry_ms = 0;
    *known = false;
    const char *query = strchr(url, '?');
    if (!query) return true;
    query++;
    while (*query) {
        const char *key = query;
        const char *equals = strchr(key, '=');
        const char *end = strchr(key, '&');
        if (!end) end = key + strlen(key);
        size_t key_len = equals && equals < end ? (size_t)(equals - key) : 0;
        bool relative = false, milliseconds = false, recognized = false;
        if (key_len && equals && equals < end) {
            if (!strncmp(key, "expires_at_ms", key_len) && key_len == strlen("expires_at_ms")) {
                recognized = true; milliseconds = true;
            } else if (!strncmp(key, "expires_at", key_len) && key_len == strlen("expires_at")) {
                recognized = true;
            } else if (!strncmp(key, "expires_in_ms", key_len) && key_len == strlen("expires_in_ms")) {
                recognized = true; relative = true; milliseconds = true;
            } else if (!strncmp(key, "expires_in", key_len) && key_len == strlen("expires_in")) {
                recognized = true; relative = true;
            } else if ((!strncmp(key, "expires", key_len) && key_len == strlen("expires")) ||
                       (!strncmp(key, "Expires", key_len) && key_len == strlen("Expires"))) {
                recognized = true;
            }
            if (recognized) {
                *known = true;
                return ai_parse_expiry(equals + 1, (size_t)(end - equals - 1), relative,
                                       milliseconds, expiry_ms);
            }
        }
        query = *end ? end + 1 : end;
    }
    return true;
}

static const char *ai_error_message(const char *code)
{
    if (!strcmp(code, "cancelled")) return "已取消拍照";
    if (!strcmp(code, "timeout")) return "拍照超时，请重新尝试";
    if (!strcmp(code, "io_error")) return "摄像头采集失败，请检查设备后重试";
    if (!strcmp(code, "invalid_argument")) return "参数无效，请检查调用参数";
    if (!strcmp(code, "invalid_handle")) return "资源已失效，请重新获取";
    if (!strcmp(code, "busy")) return "资源正在使用，请稍后重试";
    if (!strcmp(code, "no_memory")) return "可用内存不足，请释放资源后重试";
    if (!strcmp(code, "interrupted")) return "拍照被系统中断，请重新尝试";
    if (!strcmp(code, "not_active")) return "应用正在退出，无法开始新操作";
    return code;
}
#define AI_CLOUD_MAX_PENDING 2u
/* One verified shot, plus re-shoots when the hardware decoder rejects a frame.
 * This workaround exists because lisa_jpeg's hardware decoder rejects a steady
 * share of streams that decode fine on a PC; drop it once the SDK is fixed. */
#define AI_CAMERA_ATTEMPTS 3u
/* Upper bound on the extra latency re-shooting may add to one capture. */
#define AI_CAMERA_RETRY_BUDGET_MS 700u

typedef enum { AI_ASR, AI_VISION, AI_IMAGEGEN, AI_CAMERA, AI_IMAGE, AI_RECORD_RESULT } ai_kind_t;
typedef struct {
    bool used;
    uint32_t id;
    uint8_t *data;
    uint32_t size;
    uint16_t width;
    uint16_t height;
    unsigned consumers;
    lua_State *owner;
} ai_blob_t;
typedef struct {
    bool used, cancelled, terminal, ready, partial;
    bool interim, ready_sent, finish_requested;
    uint32_t id;
    ai_kind_t kind;
    session_t *session;
    miniapp_asr_t *asr;
    char text[AI_TEXT_MAX];
    char url[1024];
    uint64_t imagegen_expiry_ms;
    char error[64];
    char asr_reason[16];
    uint32_t partial_seq;
    uint32_t blob_id;
    size_t asr_input_bytes;
    char prompt[AI_PROMPT_MAX];
    uint16_t width;
    uint16_t height;
    char source[1024];
    bool source_blob;
    TickType_t capture_after;
    bool preview_wait;
    bool camera_started, camera_clock_started, camera_ui_used;
    uint32_t countdown_seconds;
    TickType_t camera_start;
    lua_State *owner;
} ai_job_t;

static void push_error(lua_State *L, const char *code);

typedef struct {
    bool used;
    uint32_t id;
    lv_img_dsc_t dsc;
    const lv_img_dsc_t *net_dsc;
    uint32_t blob_id;
    uint8_t *owned_data;
    char storage_path[MINIAPP_SANDBOX_PATH_MAX];
    lua_State *owner;
} ai_image_t;
static ai_image_t s_image;
static ai_image_t s_camera_preview_image;
static uint8_t *s_camera_preview_alt_data;
static uint8_t s_camera_preview_active;
static TickType_t s_camera_preview_next;
static SemaphoreHandle_t s_image_lock;

void miniapp_ai_image_lock(void) { if (s_image_lock) xSemaphoreTake(s_image_lock, portMAX_DELAY); }
void miniapp_ai_image_unlock(void) { if (s_image_lock) xSemaphoreGive(s_image_lock); }

static void camera_preview_release(void)
{
    miniapp_ai_image_lock();
    if (s_camera_preview_image.owned_data) psram_free(s_camera_preview_image.owned_data);
    if (s_camera_preview_alt_data) psram_free(s_camera_preview_alt_data);
    memset(&s_camera_preview_image, 0, sizeof(s_camera_preview_image));
    s_camera_preview_alt_data = NULL;
    s_camera_preview_active = 0;
    s_camera_preview_next = 0;
    miniapp_ai_image_unlock();
}
static uint32_t s_next_image_id = 1;
static char s_app_id[MINIAPP_ID_MAX + 1];
/* Lua instance owning the one-shot capture in progress. The capture stream is a
 * global device resource, so a cancelled instance must not stop a stream that a
 * replacement instance started. */
static lua_State *s_camera_owner;
static volatile uint32_t s_camera_request;

static void camera_stop_owned(lua_State *owner)
{
    if (s_camera_owner && (!owner || s_camera_owner == owner)) {
        service_camera_stop();
        s_camera_owner = NULL;
    }
}

void miniapp_ai_set_app_id(const char *id)
{
    if (!id) {
        s_app_id[0] = 0;
        return;
    }
    snprintf(s_app_id, sizeof(s_app_id), "%s", id);
}

static ai_job_t s_jobs[AI_MAX_JOBS];
static SemaphoreHandle_t s_lock;
static uint32_t s_next_id = 1;
static ai_blob_t s_blob;
static uint32_t s_next_blob_id = 1;

static bool ai_paths_related(const char *a, const char *b)
{
    size_t a_len = strlen(a), b_len = strlen(b);
    if (!strcmp(a, b)) return true;
    return (a_len < b_len && !strncmp(a, b, a_len) && b[a_len] == '/') ||
           (b_len < a_len && !strncmp(a, b, b_len) && a[b_len] == '/');
}

bool miniapp_ai_storage_path_busy(lua_State *owner, const char *relative)
{
    if (!owner || !relative || !relative[0]) return false;
    for (unsigned i = 0; i < AI_MAX_JOBS; ++i) {
        ai_job_t *job = &s_jobs[i];
        if (job->used && job->owner == owner && job->kind == AI_IMAGE &&
            !job->terminal && !strncmp(job->source, "storage://", 10) &&
            ai_paths_related(relative, job->source + 10)) return true;
    }
    return s_image.used && s_image.owner == owner && s_image.storage_path[0] &&
           ai_paths_related(relative, s_image.storage_path);
}
#define AI_RECORD_SAMPLE_RATE 16000u
#define AI_RECORD_MAX_CHUNK_MS 40u
#define AI_RECORD_MAX_CHUNK_SAMPLES ((AI_RECORD_SAMPLE_RATE * AI_RECORD_MAX_CHUNK_MS) / 1000u)
typedef struct { uint16_t samples; int16_t pcm[AI_RECORD_MAX_CHUNK_SAMPLES]; } ai_audio_chunk_t;
static QueueHandle_t s_audio_queue;
static volatile bool s_recording;
/* Read by the voice event task while written by the Lua polling task. */
static volatile bool s_record_started;
static volatile bool s_record_failed;
static bool s_record_stop_pending;
static char s_record_error[32];
static lua_State *s_record_owner;
static uint32_t s_record_seq;
static uint32_t s_record_offset_samples;
static uint32_t s_record_id;
static TickType_t s_record_start_tick;
static uint16_t s_record_chunk_samples = AI_RECORD_SAMPLE_RATE / 100u;
static uint32_t s_record_feed_events;
static uint32_t s_record_feed_samples;
static uint32_t s_record_feed_nonzero;
static uint16_t s_record_feed_peak;

static ai_job_t *job_find(uint32_t id)
{
    for (unsigned i = 0; i < AI_MAX_JOBS; ++i)
        if (s_jobs[i].used && s_jobs[i].id == id) return &s_jobs[i];
    return NULL;
}

static ai_blob_t *blob_find(uint32_t id)
{
    return s_blob.used && s_blob.id == id ? &s_blob : NULL;
}

static bool camera_pending(void)
{
    for (unsigned i = 0; i < AI_MAX_JOBS; ++i)
        if (s_jobs[i].used && s_jobs[i].kind == AI_CAMERA && !s_jobs[i].terminal) return true;
    return false;
}

static ai_job_t *job_allocate(ai_kind_t kind, lua_State *owner, bool enforce_limits)
{
    if (!s_lock) s_lock = xSemaphoreCreateMutex();
    if (!s_lock || xSemaphoreTake(s_lock, pdMS_TO_TICKS(20)) != pdTRUE) return NULL;
    ai_job_t *job = NULL;
    unsigned cloud = 0, typed = 0;
    for (unsigned i = 0; i < AI_MAX_JOBS; ++i) if (!s_jobs[i].used) { job = &s_jobs[i]; break; }
    for (unsigned i = 0; i < AI_MAX_JOBS; ++i) if (s_jobs[i].used) {
        if (s_jobs[i].kind == AI_ASR || s_jobs[i].kind == AI_VISION || s_jobs[i].kind == AI_IMAGEGEN) ++cloud;
        if (s_jobs[i].kind == kind && (kind != AI_CAMERA || s_jobs[i].owner == owner)) ++typed;
    }
    if (enforce_limits && (kind == AI_ASR || kind == AI_VISION || kind == AI_IMAGEGEN)) {
        if (cloud >= AI_CLOUD_MAX_PENDING || typed >= 1) job = NULL;
    } else if (enforce_limits && (kind == AI_CAMERA || kind == AI_IMAGE)) {
        if (typed >= 1) job = NULL;
    }
    if (!s_next_id || s_next_id > INT32_MAX) job = NULL;
    if (job) {
        memset(job, 0, sizeof(*job));
        job->used = true;
        job->kind = kind;
        job->owner = owner;
        job->id = s_next_id++;
        if (!job->id) job->id = s_next_id++;
    }
    xSemaphoreGive(s_lock);
    return job;
}

static ai_job_t *job_new(ai_kind_t kind, lua_State *owner)
{
    return job_allocate(kind, owner, true);
}

static void job_error(ai_job_t *job, const char *code)
{
    if (!job) return;
    strncpy(job->error, code ? code : "service_error", sizeof(job->error) - 1);
    job->terminal = true;
}

static void camera_job_error(ai_job_t *job, const char *code)
{
    if (s_camera_request == job->id) {
        camera_stop_owned(job->owner);
        s_camera_request = 0;
        miniapp_ui_camera_present(0, 0);
        camera_preview_release();
    }
    job->preview_wait = false;
    job_error(job, code);
}

static int push_sync_error(lua_State *L, const char *code)
{
    lua_pushboolean(L, 0);
    lua_newtable(L);
    lua_pushstring(L, code ? code : "service_error");
    lua_setfield(L, -2, "code");
    lua_pushstring(L, ai_error_message(code ? code : "service_error"));
    lua_setfield(L, -2, "message");
    return 2;
}

static int push_query_error(lua_State *L, const char *code)
{
    lua_pushnil(L);
    lua_newtable(L);
    lua_pushstring(L, code ? code : "service_error");
    lua_setfield(L, -2, "code");
    lua_pushstring(L, ai_error_message(code ? code : "service_error"));
    lua_setfield(L, -2, "message");
    return 2;
}

/* ==================== 云端识图：POST /v1/miniapp/image2text ====================
 * 小应用 AI 接口按 miniapp-ai API 走独立 HTTP 端点：OpenAI 风格 chat body，
 * 图片以 base64 data URL 内联，额度记在设备自己名下。旧的 /v1/dispatch
 * objrec 会话不再使用（云端对该路径只回 started，不会返回文本）。 */

#define AI_VISION_PATH        "/v1/miniapp/image2text"
#define AI_TEXT2IMAGE_PATH    "/v1/miniapp/text2image"
#define AI_VISION_URL_MAX     128
#define AI_VISION_TIMEOUT_S   20
#define AI_VISION_RESP_MAX    4096
#define AI_VISION_QUEUE_DEPTH 2
#define AI_VISION_TASK_STACK  6144
#define AI_VISION_TASK_PRIO   4
#define AI_IMAGEGEN_TIMEOUT_MS 120000u
#define AI_IMAGEGEN_POLL_MS    2000u
#define AI_IMAGEGEN_PROBE_S    5u

static QueueHandle_t s_vision_queue;
static bool s_vision_task_started;
static char s_vision_headers[768];

/* 请求体可能有两万多字节（JPEG base64），HTTP 客户端单次发送会失败，
 * 按 HTTPC 的流式 POST 分片投递。 */
typedef struct {
    const char *data;
    uint32_t len;
    uint32_t pos;
    char chunk[HTTP_CLIENT_BUFFER_SIZE + 1];
} ai_vision_post_t;

static ai_vision_post_t s_vision_post;

/* 云端 AI 工作线程只有一条，请求缓冲放静态区，避免在 8 KB 任务栈上再压
 * 提示词/结果/URL 这些大数组（TLS 握手本身就需要较多栈）。 */
static char s_cloud_prompt[AI_PROMPT_MAX];
static char s_cloud_text[AI_TEXT_MAX];
static char s_cloud_url[1024];
static char s_cloud_token[768];
static char s_cloud_product_id[64];
static char s_cloud_device_id[64];
static char s_cloud_pending_token[768];
static char s_cloud_pending_product_id[64];
static char s_cloud_pending_device_id[64];
static char s_cloud_identity_encoded[768];
static char s_cloud_identity_payload[768];

/* JWT 已包含 productId/deviceId；在小应用线程解析它，避免跨线程读取
 * app_datas（该接口只允许初始化安全线程直接访问）。 */
static bool ai_cloud_token_identity(const char *token, char *product_id, size_t product_cap,
                                    char *device_id, size_t device_cap)
{
    if (!token || !product_id || !device_id) return false;
    const char *first = strchr(token, '.');
    const char *second = first ? strchr(first + 1, '.') : NULL;
    if (!first || !second || second <= first + 1) return false;
    size_t encoded_len = (size_t)(second - first - 1);
    size_t padded_len = (encoded_len + 3u) & ~3u;
    if (padded_len + 1u > sizeof(s_cloud_identity_encoded)) return false;
    memcpy(s_cloud_identity_encoded, first + 1, encoded_len);
    while (encoded_len < padded_len) s_cloud_identity_encoded[encoded_len++] = '=';
    s_cloud_identity_encoded[encoded_len] = '\0';

    size_t decoded_len = 0;
    if (mbedtls_base64_decode((unsigned char *)s_cloud_identity_payload,
                              sizeof(s_cloud_identity_payload) - 1, &decoded_len,
                              (const unsigned char *)s_cloud_identity_encoded,
                              encoded_len) != 0 || decoded_len == 0) return false;
    cJSON *root = cJSON_ParseWithLength(s_cloud_identity_payload, decoded_len);
    if (!root) return false;
    cJSON *pid = cJSON_GetObjectItem(root, "productId");
    cJSON *did = cJSON_GetObjectItem(root, "deviceId");
    bool ok = cJSON_IsString(pid) && pid->valuestring && pid->valuestring[0] &&
              cJSON_IsString(did) && did->valuestring && did->valuestring[0];
    if (ok) {
        snprintf(product_id, product_cap, "%s", pid->valuestring);
        snprintf(device_id, device_cap, "%s", did->valuestring);
    }
    cJSON_Delete(root);
    return ok;
}

static PostData ai_vision_post_data(void)
{
    PostData post = {.pData = NULL, .pLength = 0};
    uint32_t left = s_vision_post.len - s_vision_post.pos;
    if (left > HTTP_CLIENT_BUFFER_SIZE) left = HTTP_CLIENT_BUFFER_SIZE;
    if (left) {
        memcpy(s_vision_post.chunk, s_vision_post.data + s_vision_post.pos, left);
        s_vision_post.pos += left;
        s_vision_post.chunk[left] = '\0';
        post.pData = s_vision_post.chunk;
        post.pLength = (INT32)left;
    }
    return post;
}

static void *ai_vision_headers_cb(void)
{
    return (void *)s_vision_headers;
}

/* 与 alarm_api.c 一致：设备模式决定云端环境前缀。 */
static const char *ai_cloud_host_suffix(void)
{
    int mode = 0;
    if (lisa_kv_get_int("user.device_mode", &mode) != 0) {
        mode = 0;
    }
    if (mode == 1) return "staging-";
    if (mode == 2) return "integration-";
    return "";
}

static void ai_cloud_finish(uint32_t job_id, const char *text, const char *url,
                            uint64_t imagegen_expiry_ms, const char *error)
{
    if (!s_lock) return;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    ai_job_t *job = job_find(job_id);
    if (job && !job->cancelled) {
        if (error) {
            snprintf(job->error, sizeof(job->error), "%s", error);
        } else {
            if (text) snprintf(job->text, sizeof(job->text), "%s", text);
            if (url) {
                snprintf(job->url, sizeof(job->url), "%s", url);
                job->imagegen_expiry_ms = imagegen_expiry_ms;
            }
        }
        job->terminal = true;
    }
    xSemaphoreGive(s_lock);
}

/* OpenAI 风格响应：choices[0].message.content。 */
static bool ai_vision_parse_text(const char *json, size_t len, char *out, size_t cap)
{
    cJSON *root = cJSON_ParseWithLength(json, len);
    if (!root) return false;

    cJSON *choices = cJSON_GetObjectItem(root, "choices");
    cJSON *message = cJSON_GetObjectItem(cJSON_GetArrayItem(choices, 0), "message");
    cJSON *content = cJSON_GetObjectItem(message, "content");
    bool ok = false;
    if (cJSON_IsString(content) && content->valuestring) {
        size_t text_len = strlen(content->valuestring);
        if (text_len < cap && ai_valid_utf8(content->valuestring, text_len)) {
            memcpy(out, content->valuestring, text_len + 1u);
            ok = text_len != 0;
        }
    }
    cJSON_Delete(root);
    return ok;
}

/* 文生图响应：顶层 url，兼容可选的 URL 或响应级过期信息。 */
static bool ai_text2image_url(const char *json, size_t len, char *out, size_t cap,
                              uint64_t *expiry_ms)
{
    cJSON *root = cJSON_ParseWithLength(json, len);
    if (!root) return false;

    cJSON *url = cJSON_GetObjectItem(root, "url");
    bool ok = cJSON_IsString(url) && url->valuestring && url->valuestring[0];
    if (ok) {
        size_t url_len = strlen(url->valuestring);
        uint64_t parsed_expiry = 0;
        bool expiry_known = false;
        ok = url_len <= AI_IMAGEGEN_MAX_URL_BYTES && url_len < cap &&
             !strncmp(url->valuestring, "https://", 8) &&
             ai_valid_utf8(url->valuestring, url_len);
        if (ok && !ai_imagegen_url_expiry(url->valuestring, &parsed_expiry, &expiry_known)) ok = false;
        if (ok && !expiry_known) {
            const char *keys[] = {"expires_at_ms", "expires_at", "expires_in_ms", "expires_in"};
            const bool relative[] = {false, false, true, true};
            const bool milliseconds[] = {true, false, true, false};
            for (size_t i = 0; i < sizeof(keys) / sizeof(keys[0]); ++i) {
                cJSON *field = cJSON_GetObjectItem(root, keys[i]);
                if (!field) continue;
                char number[32];
                const char *value = NULL;
                size_t value_len = 0;
                if (cJSON_IsNumber(field)) {
                    int n = snprintf(number, sizeof(number), "%.0f", field->valuedouble);
                    if (n > 0 && (size_t)n < sizeof(number)) { value = number; value_len = (size_t)n; }
                } else if (cJSON_IsString(field) && field->valuestring) {
                    value = field->valuestring; value_len = strlen(value);
                }
                if (!value || !ai_parse_expiry(value, value_len, relative[i], milliseconds[i], &parsed_expiry)) {
                    ok = false;
                } else {
                    expiry_known = true;
                }
                break;
            }
        }
        if (ok) memcpy(out, url->valuestring, url_len + 1u);
        if (ok && expiry_ms) *expiry_ms = expiry_known ? parsed_expiry : 0;
    }
    cJSON_Delete(root);
    return ok;
}

static bool ai_imagegen_display_url(char *url, size_t cap)
{
    /* The drawing CDN serves multi-megapixel originals. Request a baseline JPG
     * within the device's 320x240 source budget before allocating decoder RAM.
     * Only transform bare URLs from this CDN; other providers keep their URL. */
    const char *prefix = "https://cdn.iflyos.cn/";
    const char *resize = "?x-oss-process=image/resize,m_lfit,w_320,h_240/format,jpg/interlace,0";
    if (strncmp(url, prefix, strlen(prefix)) || strchr(url, '?')) return true;
    size_t length = strlen(url), extra = strlen(resize);
    if (length + extra > AI_IMAGEGEN_MAX_URL_BYTES || length + extra >= cap) return false;
    memcpy(url + length, resize, extra + 1);
    return true;
}

static bool ai_imagegen_active(uint32_t job_id)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    ai_job_t *job = job_find(job_id);
    bool active = job && !job->cancelled && job->kind == AI_IMAGEGEN;
    xSemaphoreGive(s_lock);
    return active;
}

static const char *ai_imagegen_wait_ready(uint32_t job_id, const char *url, TickType_t started)
{
    HTTPParameters *params = lisa_mem_calloc(1, sizeof(*params));
    if (!params) return "no_memory";
    const char *error = "timeout";
    while (xTaskGetTickCount() - started < pdMS_TO_TICKS(AI_IMAGEGEN_TIMEOUT_MS)) {
        if (!ai_imagegen_active(job_id)) { error = "cancelled"; break; }
        memset(params, 0, sizeof(*params));
        snprintf(params->Uri, sizeof(params->Uri), "%s", url);
        params->HttpVerb = VerbHead;
        params->nTimeout = AI_IMAGEGEN_PROBE_S;
        HTTP_CLIENT info = {0};
        int rc = HTTPC_open(params);
        if (rc == 0) rc = HTTPC_request(params, NULL);
        if (rc == 0) rc = HTTPC_get_request_info(params, &info);
        HTTPC_close(params);
        LISA_LOGI("miniapp.ai", "imagegen ready probe id=%u rc=%d status=%u bytes=%u",
                  (unsigned)job_id, rc, (unsigned)info.HTTPStatusCode,
                  (unsigned)info.TotalResponseBodyLength);
        if (!ai_imagegen_active(job_id)) { error = "cancelled"; break; }
        if (xTaskGetTickCount() - started >= pdMS_TO_TICKS(AI_IMAGEGEN_TIMEOUT_MS)) break;
        if (rc == 0 && info.HTTPStatusCode == 200) {
            error = info.TotalResponseBodyLength > MINIAPP_IMAGE_MAX_SOURCE_BYTES ? "too_large" : NULL;
            break;
        }
        /* The service returns a URL before the object exists. Poll that URL,
         * never re-submit text2image (which starts another billed generation). */
        if (rc == 0 && info.HTTPStatusCode != 404 && info.HTTPStatusCode != 202 &&
            info.HTTPStatusCode != 429 && info.HTTPStatusCode < 500) {
            error = "network_error";
            break;
        }
        for (unsigned waited = 0; waited < AI_IMAGEGEN_POLL_MS; waited += 100u) {
            if (!ai_imagegen_active(job_id) ||
                xTaskGetTickCount() - started >= pdMS_TO_TICKS(AI_IMAGEGEN_TIMEOUT_MS)) break;
            vTaskDelay(pdMS_TO_TICKS(100u));
        }
    }
    lisa_mem_free(params);
    return error;
}

static void ai_cloud_run(uint32_t job_id)
{
    TickType_t started = xTaskGetTickCount();
    uint8_t *jpg = NULL;
    char *b64 = NULL;
    char *body = NULL;
    char *resp = NULL;
    char *prompt = s_cloud_prompt;
    char *text = s_cloud_text;
    char *image_url = s_cloud_url;
    uint64_t imagegen_expiry_ms = 0;
    HTTPParameters *hp = NULL;
    memset(s_cloud_prompt, 0, sizeof(s_cloud_prompt));
    memset(s_cloud_text, 0, sizeof(s_cloud_text));
    memset(s_cloud_url, 0, sizeof(s_cloud_url));
    uint32_t size = 0;
    bool opened = false;
    const char *error = NULL;

    xSemaphoreTake(s_lock, portMAX_DELAY);
    ai_job_t *job = job_find(job_id);
    bool active = job && !job->cancelled;
    bool imagegen = active && job->kind == AI_IMAGEGEN;
    if (active) {
        snprintf(prompt, sizeof(s_cloud_prompt), "%s", job->prompt);
        snprintf(s_cloud_token, sizeof(s_cloud_token), "%s", s_cloud_pending_token);
        snprintf(s_cloud_product_id, sizeof(s_cloud_product_id), "%s", s_cloud_pending_product_id);
        snprintf(s_cloud_device_id, sizeof(s_cloud_device_id), "%s", s_cloud_pending_device_id);
    }
    ai_blob_t *blob = (active && !imagegen && job->blob_id) ? blob_find(job->blob_id) : NULL;
    if (blob && blob->data && blob->size) {
        size = blob->size;
        jpg = lisa_mem_alloc(size);
        if (jpg) memcpy(jpg, blob->data, size);
    }
    xSemaphoreGive(s_lock);

    if (imagegen ? !prompt[0] : !jpg) {
        ai_cloud_finish(job_id, NULL, NULL, 0, imagegen ? "service_error" : "no_memory");
        return;
    }

    if (imagegen) {
        const char *pfx = "{\"text\":\"";
        const char *sfx = "\"}";
        size_t cap = strlen(pfx) + strlen(sfx) + 2 * strlen(prompt) + 2;
        body = psram_malloc(cap);
        if (!body) {
            error = "no_memory";
            goto done;
        }
        char *w = body;
        size_t n = strlen(pfx);
        memcpy(w, pfx, n); w += n;
        for (const char *p = prompt; *p; ++p) {
            if (*p == '"' || *p == '\\') *w++ = '\\';
            if ((unsigned char)*p >= 0x20) *w++ = *p;
        }
        n = strlen(sfx);
        memcpy(w, sfx, n); w += n;
        *w = '\0';
    } else {
        size_t b64_cap = 4 * ((size + 2) / 3) + 1;
        size_t b64_len = 0;
        b64 = psram_malloc(b64_cap);
        if (!b64 || mbedtls_base64_encode((unsigned char *)b64, b64_cap, &b64_len, jpg, size) != 0) {
            error = "no_memory";
            goto done;
        }

        const char *pfx = "{\"stream\":false,\"messages\":[{\"role\":\"user\",\"content\":["
                          "{\"type\":\"text\",\"text\":\"";
        const char *mid = "\"},{\"type\":\"image_url\",\"image_url\":{\"url\":\"data:image/jpeg;base64,";
        const char *sfx = "\"}}]}]}";
        size_t cap = strlen(pfx) + strlen(mid) + strlen(sfx) + 2 * strlen(prompt) + 2 + b64_len + 1;
        body = psram_malloc(cap);
        if (!body) {
            error = "no_memory";
            goto done;
        }
        char *w = body;
        size_t n = strlen(pfx);
        memcpy(w, pfx, n); w += n;
        for (const char *p = prompt; *p; ++p) {
            if (*p == '"' || *p == '\\') *w++ = '\\';
            if ((unsigned char)*p >= 0x20) *w++ = *p;
        }
        n = strlen(mid);
        memcpy(w, mid, n); w += n;
        memcpy(w, b64, b64_len); w += b64_len;
        n = strlen(sfx);
        memcpy(w, sfx, n); w += n;
        *w = '\0';
    }

    if (!s_cloud_token[0] || !s_cloud_product_id[0] || !s_cloud_device_id[0]) {
        error = "service_error";
        goto done;
    }
    snprintf(s_vision_headers, sizeof(s_vision_headers),
             "Content-Type:application/json&Authorization:Bearer %s&x-product-id:%s&x-device-id:%s",
             s_cloud_token, s_cloud_product_id, s_cloud_device_id);

    char url[AI_VISION_URL_MAX];
    snprintf(url, sizeof(url), "https://%sapi.listenai.com%s", ai_cloud_host_suffix(),
             imagegen ? AI_TEXT2IMAGE_PATH : AI_VISION_PATH);

    hp = lisa_mem_calloc(1, sizeof(*hp));
    if (!hp) {
        error = "no_memory";
        goto done;
    }
    if (strlen(url) >= sizeof(hp->Uri)) {
        error = "service_error";
        goto done;
    }
    strcpy(hp->Uri, url);
    hp->HttpVerb = VerbPost;
    hp->nTimeout = AI_VISION_TIMEOUT_S;

    s_vision_post.data = body;
    s_vision_post.len = (uint32_t)strlen(body);
    s_vision_post.pos = 0;
    /* HTTPClient 首次发送使用 pData，随后调用分片回调；但 pLength 同时
     * 会被写入 HTTP Content-Length，所以这里必须填完整 body 长度。
     * 首片的实际长度由 ai_vision_post_data() 返回的字符串长度确定，
     * 后续分片由回调继续投递。 */
    PostData first_post = ai_vision_post_data();
    hp->pData = first_post.pData;
    hp->pLength = s_vision_post.len;

    if (HTTPC_open(hp) != 0) {
        error = "network_error";
        goto done;
    }
    opened = true;
    int req_rc = HTTPC_request_r(hp, ai_vision_headers_cb, ai_vision_post_data);

    HTTP_CLIENT info = {0};
    int info_rc = HTTPC_get_request_info(hp, &info);

    resp = psram_malloc(AI_VISION_RESP_MAX);
    UINT32 got = 0;
    if (resp) {
        while (got + 1 < AI_VISION_RESP_MAX) {
            UINT32 n = 0;
            int rc = HTTPC_read(hp, (uint8_t *)resp + got, (UINT32)(AI_VISION_RESP_MAX - got - 1), &n);
            got += n;
            if (rc == HTTP_CLIENT_EOS || n == 0) break;
            if (rc != 0) break;
        }
        resp[got] = '\0';
    }

    LISA_LOGI("miniapp.ai", "%s req=%d info=%d status=%d body=%u",
              imagegen ? "text2image" : "image2text",
              req_rc, info_rc, (int)info.HTTPStatusCode, (unsigned)got);
    if (got) LISA_LOGI("miniapp.ai", "%s resp: %.240s", imagegen ? "text2image" : "image2text", resp);

    if (req_rc != 0 || info_rc != 0 || !resp) {
        error = "network_error";
        goto done;
    }

    if (info.HTTPStatusCode == 401) {
        error = "auth_error";
        goto done;
    }
    if (info.HTTPStatusCode == 403) {
        error = "quota_exceeded";
        goto done;
    }
    if (info.HTTPStatusCode == 409) {
        error = "busy";
        goto done;
    }
    if (info.HTTPStatusCode == 429) {
        error = "rate_limited";
        goto done;
    }
    if (info.HTTPStatusCode != 200 || got == 0) {
        error = "service_error";
        goto done;
    }
    if (imagegen) {
        if (!ai_text2image_url(resp, got, image_url, sizeof(s_cloud_url), &imagegen_expiry_ms)) {
            error = "service_error";
            goto done;
        }
        if (!ai_imagegen_display_url(image_url, sizeof(s_cloud_url))) {
            error = "too_large";
            goto done;
        }
    } else if (!ai_vision_parse_text(resp, got, text, sizeof(s_cloud_text))) {
        error = "service_error";
        goto done;
    }

done:
    if (opened) HTTPC_close(hp);
    if (hp) lisa_mem_free(hp);
    if (resp) psram_free(resp);
    if (body) psram_free(body);
    if (b64) psram_free(b64);
    if (jpg) lisa_mem_free(jpg);
    /* Release the POST connection and buffers before probing the CDN. Waiting
     * stays on miniapp.ai so the Lua task can render, cancel and handle keys. */
    if (!error && imagegen) error = ai_imagegen_wait_ready(job_id, image_url, started);
    if (error) ai_cloud_finish(job_id, NULL, NULL, 0, error);
    else ai_cloud_finish(job_id, text[0] ? text : NULL, image_url[0] ? image_url : NULL,
                         imagegen_expiry_ms, NULL);
}

static void ai_cloud_worker(void *arg)
{
    (void)arg;
    uint32_t job_id;
    for (;;) {
        if (xQueueReceive(s_vision_queue, &job_id, portMAX_DELAY) == pdTRUE) {
            ai_cloud_run(job_id);
        }
    }
}

static bool ai_cloud_start(uint32_t job_id)
{
    const char *token = get_lsc_jwt_token();
    if (!token || !token[0]) return false;
    if (!s_lock || xSemaphoreTake(s_lock, portMAX_DELAY) != pdTRUE) return false;
    ai_job_t *job = job_find(job_id);
    if (!job || job->cancelled) {
        xSemaphoreGive(s_lock);
        return false;
    }
    if (!ai_cloud_token_identity(token, s_cloud_pending_product_id, sizeof(s_cloud_pending_product_id),
                                 s_cloud_pending_device_id, sizeof(s_cloud_pending_device_id))) {
        xSemaphoreGive(s_lock);
        return false;
    }
    snprintf(s_cloud_pending_token, sizeof(s_cloud_pending_token), "%s", token);
    xSemaphoreGive(s_lock);

    if (!s_vision_queue) {
        s_vision_queue = xQueueCreate(AI_VISION_QUEUE_DEPTH, sizeof(uint32_t));
    }
    if (!s_vision_queue) return false;
    if (!s_vision_task_started) {
        const lisa_thread_attr_t attr = {
            .name = "miniapp.ai", .stack_size = AI_VISION_TASK_STACK, .priority = AI_VISION_TASK_PRIO,
        };
        if (!lisa_thread_create(&attr, ai_cloud_worker, NULL)) return false;
        s_vision_task_started = true;
    }
    return xQueueSend(s_vision_queue, &job_id, 0) == pdTRUE;
}

typedef struct {
    uint32_t id;
    ai_kind_t kind;
    bool ready;
    bool partial;
    bool terminal;
    char text[AI_TEXT_MAX];
    char url[1024];
    uint64_t imagegen_expiry_ms;
    char error[64];
    char asr_reason[16];
} ai_cloud_snapshot_t;

/* Copy asynchronous cloud state while holding the mutex. Lua callbacks run
 * after the mutex is released because callbacks may call ai.cancel(). */
static bool ai_cloud_snapshot(lua_State *L, ai_job_t *job, ai_cloud_snapshot_t *snapshot)
{
    if (!s_lock || !job || !snapshot || xSemaphoreTake(s_lock, portMAX_DELAY) != pdTRUE) return false;
    bool eligible = job->used && !job->cancelled && job->owner == L &&
                    (job->kind == AI_ASR || job->kind == AI_VISION || job->kind == AI_IMAGEGEN);
    if (!eligible) {
        xSemaphoreGive(s_lock);
        return false;
    }
    memset(snapshot, 0, sizeof(*snapshot));
    snapshot->id = job->id;
    snapshot->kind = job->kind;
    snapshot->ready = job->kind == AI_ASR && job->ready && !job->ready_sent && !job->terminal;
    snapshot->partial = job->kind == AI_ASR && job->partial && !job->terminal;
    snapshot->terminal = job->terminal;
    snprintf(snapshot->text, sizeof(snapshot->text), "%s", job->text);
    snprintf(snapshot->url, sizeof(snapshot->url), "%s", job->url);
    snapshot->imagegen_expiry_ms = job->imagegen_expiry_ms;
    snprintf(snapshot->error, sizeof(snapshot->error), "%s", job->error);
    snprintf(snapshot->asr_reason, sizeof(snapshot->asr_reason), "%s", job->asr_reason);
    if (snapshot->kind == AI_IMAGEGEN && snapshot->terminal && !snapshot->error[0] &&
        snapshot->imagegen_expiry_ms && !ai_expiry_min_valid(snapshot->imagegen_expiry_ms)) {
        snprintf(snapshot->error, sizeof(snapshot->error), "%s", "timeout");
        snapshot->url[0] = '\0';
    }
    if (snapshot->ready) job->ready_sent = true;
    if (snapshot->partial) job->partial = false;
    bool deliver = snapshot->ready || snapshot->partial || snapshot->terminal;
    xSemaphoreGive(s_lock);
    return deliver;
}

static void ai_cloud_job_release(uint32_t id)
{
    session_t *session = NULL;
    miniapp_asr_t *asr = NULL;
    ai_kind_t kind = AI_ASR;
    uint32_t blob_id = 0;
    if (!s_lock || xSemaphoreTake(s_lock, portMAX_DELAY) != pdTRUE) return;
    ai_job_t *job = job_find(id);
    if (!job || !job->used || !job->terminal) {
        xSemaphoreGive(s_lock);
        return;
    }
    session = job->session;
    asr = job->asr;
    kind = job->kind;
    blob_id = job->blob_id;
    job->session = NULL;
    job->asr = NULL;
    memset(job, 0, sizeof(*job));
    xSemaphoreGive(s_lock);

    if (session) session_destroy(session);
    if (asr) miniapp_asr_destroy(asr);
    if (kind == AI_VISION) {
        ai_blob_t *blob = blob_find(blob_id);
        if (blob && blob->consumers) blob->consumers--;
    }
}

static void ai_asr_timeout(uint32_t id)
{
    miniapp_asr_t *asr = NULL;
    if (!s_lock || xSemaphoreTake(s_lock, portMAX_DELAY) != pdTRUE) return;
    ai_job_t *job = job_find(id);
    if (job && job->used && job->kind == AI_ASR && !job->terminal && job->asr &&
        miniapp_asr_expired(job->asr)) {
        asr = job->asr;
        job->asr = NULL;
        snprintf(job->error, sizeof(job->error), "%s", "timeout");
        job->terminal = true;
    }
    xSemaphoreGive(s_lock);
    if (asr) {
        miniapp_asr_cancel(asr);
        miniapp_asr_destroy(asr);
    }
}

static void ai_cloud_deliver(lua_State *L, const ai_cloud_snapshot_t *snapshot)
{
    const char *cb = snapshot->kind == AI_ASR ? "on_asr_event" :
                     snapshot->kind == AI_VISION ? "on_vision_result" : "on_imagegen_result";
    lua_getglobal(L, cb);
    if (!lua_isfunction(L, -1)) {
        if (!lua_isnil(L, -1)) luaL_error(L, "%s must be a function", cb);
        lua_pop(L, 1);
        return;
    }
    lua_pushinteger(L, snapshot->id);
    lua_newtable(L);
    if (snapshot->error[0]) {
        push_error(L, snapshot->error);
        lua_setfield(L, -2, "error");
        if (snapshot->kind == AI_ASR) {
            lua_pushliteral(L, "error");
            lua_setfield(L, -2, "type");
        }
    } else if (snapshot->ready) {
        lua_pushliteral(L, "ready");
        lua_setfield(L, -2, "type");
    } else if (snapshot->kind == AI_IMAGEGEN) {
        lua_pushstring(L, snapshot->url);
        lua_setfield(L, -2, "url");
        lua_pushliteral(L, "image/jpeg");
        lua_setfield(L, -2, "content_type");
    } else {
        lua_pushstring(L, snapshot->text);
        lua_setfield(L, -2, "text");
        if (snapshot->kind == AI_ASR) {
            lua_pushstring(L, snapshot->terminal ? "final" : "partial");
            lua_setfield(L, -2, "type");
            if (snapshot->terminal) {
                lua_pushstring(L, snapshot->asr_reason[0] ? snapshot->asr_reason : "end_of_input");
                lua_setfield(L, -2, "reason");
            }
        } else {
            lua_pushliteral(L, "result");
            lua_setfield(L, -2, "type");
        }
    }
    miniapp_runtime_callback_budget(L);
    int rc = lua_pcall(L, 2, 0, 0);
    if (rc != LUA_OK) {
        const char *msg = lua_tostring(L, -1);
        LISA_LOGE("miniapp.ai", "callback %s failed: %s", cb, msg ? msg : "unknown");
        lua_error(L);
    }
}

const lv_img_dsc_t *miniapp_ai_image_get(uint32_t image_id)
{
    if (s_image.used && s_image.id == image_id) return &s_image.dsc;
    return s_camera_preview_image.used && s_camera_preview_image.id == image_id
               ? &s_camera_preview_image.dsc : NULL;
}

bool miniapp_ai_image_valid(lua_State *L, uint32_t image_id)
{
    return s_image.used && s_image.id == image_id && s_image.owner == L;
}

bool miniapp_ai_image_is_dynamic(uint32_t image_id)
{
    bool dynamic;
    miniapp_ai_image_lock();
    dynamic = s_camera_preview_image.used && s_camera_preview_image.id == image_id;
    miniapp_ai_image_unlock();
    return dynamic;
}

static bool camera_preview_update(ai_job_t *job)
{
    lua_State *L = job->owner;
    uint16_t full_w = 0, full_h = 0, width, height;
    uint32_t bytes;
    if (service_camera_get_framesize(&full_w, &full_h) != 0 || !full_w || !full_h) {
        camera_job_error(job, "io_error");
        return false;
    }
    width = full_w / 2U; height = full_h / 2U; bytes = (uint32_t)width * height * 2U;
    miniapp_ai_image_lock();
    if (!s_camera_preview_image.used || s_camera_preview_image.dsc.header.w != width ||
        s_camera_preview_image.dsc.header.h != height) {
        if (s_camera_preview_image.owned_data) psram_free(s_camera_preview_image.owned_data);
        if (s_camera_preview_alt_data) psram_free(s_camera_preview_alt_data);
        memset(&s_camera_preview_image, 0, sizeof(s_camera_preview_image));
        s_camera_preview_alt_data = NULL;
        s_camera_preview_image.owned_data = heap_caps_aligned_alloc_try(
            32, bytes, MALLOC_CAP_DEFAULT | MALLOC_CAP_SPIRAM);
        s_camera_preview_alt_data = s_camera_preview_image.owned_data ? heap_caps_aligned_alloc_try(
            32, bytes, MALLOC_CAP_DEFAULT | MALLOC_CAP_SPIRAM) : NULL;
        if (!s_camera_preview_image.owned_data || !s_camera_preview_alt_data) {
            if (s_camera_preview_image.owned_data) psram_free(s_camera_preview_image.owned_data);
            if (s_camera_preview_alt_data) psram_free(s_camera_preview_alt_data);
            memset(&s_camera_preview_image, 0, sizeof(s_camera_preview_image));
            s_camera_preview_alt_data = NULL;
            miniapp_ai_image_unlock();
            camera_job_error(job, "no_memory");
            return false;
        }
        s_camera_preview_active = 0;
        s_camera_preview_image.id = s_next_image_id++; if (!s_camera_preview_image.id) s_camera_preview_image.id = s_next_image_id++;
        s_camera_preview_image.used = true; s_camera_preview_image.owner = L;
        s_camera_preview_image.dsc.header.cf = LV_IMG_CF_TRUE_COLOR;
        s_camera_preview_image.dsc.header.w = width; s_camera_preview_image.dsc.header.h = height;
        s_camera_preview_image.dsc.data = s_camera_preview_image.owned_data;
        s_camera_preview_image.dsc.data_size = bytes;
    }
    if (s_camera_preview_image.used && s_camera_preview_next &&
        (int32_t)(xTaskGetTickCount() - s_camera_preview_next) < 0) {
        miniapp_ai_image_unlock();
        return true;
    }
    uint8_t next = (uint8_t)(s_camera_preview_active ^ 1U);
    uint8_t *capture_buffer = next ? s_camera_preview_alt_data : s_camera_preview_image.owned_data;
    miniapp_ai_image_unlock();
    s_camera_owner = L;
    if (service_camera_capture_preview(capture_buffer, bytes) != 0) {
        camera_job_error(job, "io_error");
        return false;
    }
    miniapp_ai_image_lock();
    s_camera_preview_active = next;
    s_camera_preview_image.dsc.data = next ? s_camera_preview_alt_data : s_camera_preview_image.owned_data;
    /* Keep the stable 10 FPS cap; faster polling makes the DVP queue drop
     * frames faster than mini3 can consume them. */
    s_camera_preview_next = xTaskGetTickCount() + pdMS_TO_TICKS(100);
    uint32_t image_id = s_camera_preview_image.id;
    miniapp_ai_image_unlock();
    uint32_t remaining = 0;
    if (job->countdown_seconds) {
        TickType_t left = job->capture_after - xTaskGetTickCount();
        remaining = ((int32_t)left > 0) ? (left * portTICK_PERIOD_MS + 999U) / 1000U : 0;
    }
    miniapp_ui_camera_present(image_id, remaining);
    job->camera_ui_used = true;
    return true;
}

bool miniapp_ai_camera_active(void)
{
    return s_camera_request != 0;
}

bool miniapp_ai_camera_button(lua_State *owner, bool long_hold)
{
    ai_job_t *job = job_find(s_camera_request);
    if (!job || job->owner != owner || job->terminal) return false;
    if (long_hold) camera_job_error(job, "cancelled");
    else if (!job->countdown_seconds) job->preview_wait = false;
    return true;
}

const uint8_t *miniapp_ai_blob_data(uint32_t blob_id, uint32_t *size)
{
    ai_blob_t *blob = blob_find(blob_id);
    if (!blob || !blob->data || !blob->size) return NULL;
    if (size) *size = blob->size;
    return blob->data;
}

bool miniapp_ai_blob_consumer_acquire(uint32_t blob_id)
{
    miniapp_ai_image_lock();
    ai_blob_t *blob = blob_find(blob_id);
    bool ok = blob && blob->data && blob->size && blob->consumers == 0;
    if (ok) blob->consumers++;
    miniapp_ai_image_unlock();
    return ok;
}

void miniapp_ai_blob_consumer_release(uint32_t blob_id)
{
    miniapp_ai_image_lock();
    ai_blob_t *blob = blob_find(blob_id);
    if (blob && blob->consumers) blob->consumers--;
    miniapp_ai_image_unlock();
}

static int ai_cancel(lua_State *L)
{
    lua_Integer value = lua_isinteger(L, 1) ? lua_tointeger(L, 1) : 0;
    uint32_t id = value > 0 && value <= INT32_MAX ? (uint32_t)value : 0;
    session_t *session = NULL;
    miniapp_asr_t *asr = NULL;
    ai_kind_t kind = AI_ASR;
    uint32_t blob_id = 0;
    bool source_blob = false;
    bool image_ready = false;
    bool record_active = false;
    if (!s_lock || xSemaphoreTake(s_lock, portMAX_DELAY) != pdTRUE) {
        lua_pushboolean(L, 0);
        return 1;
    }
    ai_job_t *job = job_find(id);
    if (!job || job->owner != L || job->cancelled) {
        xSemaphoreGive(s_lock);
        lua_pushboolean(L, 0);
        return 1;
    }
    if (job->kind == AI_CAMERA) {
        uint32_t photo = job->blob_id;
        xSemaphoreGive(s_lock);
        camera_job_error(job, "cancelled");
        if (s_blob.used && s_blob.id == photo && s_blob.owner == L && !s_blob.consumers) {
            image_jpeg_free(s_blob.data);
            memset(&s_blob, 0, sizeof(s_blob));
        }
        memset(job, 0, sizeof(*job));
        lua_pushboolean(L, 1);
        return 1;
    }

    job->cancelled = true;
    session = job->session;
    asr = job->asr;
    kind = job->kind;
    image_ready = kind == AI_IMAGE && job->terminal && !job->error[0];
    record_active = kind == AI_RECORD_RESULT && s_record_owner == L && s_record_id == id;
    blob_id = job->blob_id;
    source_blob = job->source_blob;
    job->session = NULL;
    job->asr = NULL;
    memset(job, 0, sizeof(*job));
    xSemaphoreGive(s_lock);

    if (record_active) {
        s_recording = false;
        s_record_owner = NULL;
        s_record_started = false;
        s_record_failed = false;
        s_record_stop_pending = false;
        s_record_error[0] = 0;
        if (s_audio_queue) xQueueReset(s_audio_queue);
    }

    if (session) {
        session_cancel(session);
        session_destroy(session);
    }
    if (asr) {
        miniapp_asr_cancel(asr);
        miniapp_asr_destroy(asr);
    }
    if (kind == AI_VISION || (kind == AI_IMAGE && source_blob)) {
        ai_blob_t *blob = blob_find(blob_id);
        if (blob && blob->consumers) blob->consumers--;
    }
    if (image_ready && s_image.used && s_image.owner == L && s_image.blob_id == blob_id) {
        miniapp_ai_image_lock();
        if (s_image.owned_data) psram_free(s_image.owned_data);
        else if (s_image.net_dsc) lv_img_net_free((lv_img_dsc_t *)s_image.net_dsc);
        memset(&s_image, 0, sizeof(s_image));
        miniapp_ai_image_unlock();
    }
    lua_pushboolean(L, 1); return 1;
}

static int ai_camera_cancel(lua_State *L)
{
    lua_Integer value = lua_isinteger(L, 1) ? lua_tointeger(L, 1) : 0;
    ai_job_t *job = value > 0 && value <= INT32_MAX ? job_find((uint32_t)value) : NULL;
    if (!job || job->kind != AI_CAMERA || job->owner != L) {
        lua_pushboolean(L, false);
        return 1;
    }
    return ai_cancel(L);
}

static int ai_image_cancel(lua_State *L)
{
    lua_Integer value = lua_isinteger(L, 1) ? lua_tointeger(L, 1) : 0;
    ai_job_t *job = value > 0 && value <= INT32_MAX ? job_find((uint32_t)value) : NULL;
    if (!job || job->kind != AI_IMAGE || job->owner != L) {
        lua_pushboolean(L, false);
        return 1;
    }
    return ai_cancel(L);
}

static void miniapp_asr_event(miniapp_asr_t *asr, miniapp_asr_event_t event,
                              const char *text, bool final, const char *error,
                              void *user)
{
    ai_job_t *job = (ai_job_t *)user;
    if (!asr || !job || !s_lock || xSemaphoreTake(s_lock, portMAX_DELAY) != pdTRUE) return;
    /* The websocket callback can race Lua-side cancellation and slot reuse.
     * Match the callback to the exact ASR instance before touching the job. */
    if (!job->used || job->cancelled || job->terminal || job->kind != AI_ASR || job->asr != asr) {
        xSemaphoreGive(s_lock);
        return;
    }
    if (event == MINIAPP_ASR_STARTED) {
        job->ready = true;
    } else if (event == MINIAPP_ASR_TEXT) {
        snprintf(job->text, sizeof(job->text), "%s", text ? text : "");
        job->partial = !final;
        if (final) snprintf(job->asr_reason, sizeof(job->asr_reason), "%s", "end_of_input");
    } else if (event == MINIAPP_ASR_FINISHED) {
        job->terminal = true;
        if (!job->asr_reason[0]) snprintf(job->asr_reason, sizeof(job->asr_reason), "%s", "end_of_input");
    } else if (event == MINIAPP_ASR_ERROR) {
        snprintf(job->error, sizeof(job->error), "%s", error && error[0] ? error : "service_error");
        job->terminal = true;
    }
    xSemaphoreGive(s_lock);
}

static int ai_asr_open(lua_State *L)
{
    bool interim = false, vad = false;
    if (!lua_isnoneornil(L, 1)) {
        luaL_checktype(L, 1, LUA_TTABLE);
        lua_getfield(L, 1, "interim_results"); if (!lua_isnil(L, -1)) interim = lua_toboolean(L, -1); lua_pop(L, 1);
        lua_getfield(L, 1, "vad"); if (!lua_isnil(L, -1)) vad = lua_toboolean(L, -1); lua_pop(L, 1);
    }
    lua_getglobal(L, "on_asr_event");
    bool have_event = lua_isfunction(L, -1);
    lua_pop(L, 1);
    if (!have_event) {
        ai_job_t *invalid = job_allocate(AI_ASR, L, false);
        if (!invalid) return luaL_error(L, "cloud AI result capacity exhausted");
        job_error(invalid, "invalid_argument");
        lua_pushinteger(L, invalid->id);
        return 1;
    }
    ai_job_t *job = job_new(AI_ASR, L);
    if (!job) {
        job = job_allocate(AI_ASR, L, false);
        if (!job) return luaL_error(L, "cloud AI result capacity exhausted");
        job_error(job, "busy");
        lua_pushinteger(L, job->id);
        return 1;
    }
    job->interim = interim;
    job->asr = miniapp_asr_create(interim, vad, miniapp_asr_event, job);
    if (!job->asr || miniapp_asr_start(job->asr) != 0) {
        job_error(job, "service_error");
    }
    snprintf(job->asr_reason, sizeof(job->asr_reason), "%s", "end_of_input");
    lua_pushinteger(L, job->id); return 1;
}

static int ai_asr_write(lua_State *L)
{
    lua_Integer id = luaL_checkinteger(L, 1);
    size_t n; const char *data = luaL_checklstring(L, 2, &n);
    if (id <= 0 || !data || !n || (n & 1U)) return push_sync_error(L, "invalid_argument");
    if (!s_lock || xSemaphoreTake(s_lock, portMAX_DELAY) != pdTRUE)
        return push_sync_error(L, "would_block");
    ai_job_t *job = job_find((uint32_t)id);
    if (!job || job->kind != AI_ASR) {
        xSemaphoreGive(s_lock);
        return push_sync_error(L, "invalid_handle");
    }
    if (job->terminal) {
        xSemaphoreGive(s_lock);
        return push_sync_error(L, "invalid_state");
    }
    if (!job->asr) {
        xSemaphoreGive(s_lock);
        return push_sync_error(L, "service_error");
    }
    if (!job->ready) {
        xSemaphoreGive(s_lock);
        return push_sync_error(L, "not_ready");
    }
    if (n > AI_ASR_MAX_INPUT_BYTES || job->asr_input_bytes > AI_ASR_MAX_INPUT_BYTES - n) {
        xSemaphoreGive(s_lock);
        return push_sync_error(L, "too_large");
    }
    miniapp_asr_t *asr = job->asr;
    xSemaphoreGive(s_lock);
    int rc = miniapp_asr_write(asr, (const uint8_t *)data, (uint32_t)n);
    if (rc != 0) return push_sync_error(L, "would_block");
    if (s_lock && xSemaphoreTake(s_lock, portMAX_DELAY) == pdTRUE) {
        job = job_find((uint32_t)id);
        if (job && job->kind == AI_ASR) job->asr_input_bytes += n;
        xSemaphoreGive(s_lock);
    }
    lua_pushboolean(L, 1); return 1;
}

static int ai_asr_finish(lua_State *L)
{
    lua_Integer id = luaL_checkinteger(L, 1);
    if (!s_lock || xSemaphoreTake(s_lock, portMAX_DELAY) != pdTRUE)
        return push_sync_error(L, "would_block");
    ai_job_t *job = id > 0 ? job_find((uint32_t)id) : NULL;
    if (!job || job->kind != AI_ASR) {
        xSemaphoreGive(s_lock);
        return push_sync_error(L, "invalid_handle");
    }
    if (job->terminal) {
        xSemaphoreGive(s_lock);
        return push_sync_error(L, "invalid_state");
    }
    if (!job->asr) {
        xSemaphoreGive(s_lock);
        return push_sync_error(L, "service_error");
    }
    if (!job->ready) {
        xSemaphoreGive(s_lock);
        return push_sync_error(L, "not_ready");
    }
    miniapp_asr_t *asr = job->asr;
    job->finish_requested = true;
    snprintf(job->asr_reason, sizeof(job->asr_reason), "%s", "manual");
    xSemaphoreGive(s_lock);
    if (miniapp_asr_finish(asr) != 0) return push_sync_error(L, "service_error");
    lua_pushboolean(L, 1); return 1;
}

static int ai_record_start(lua_State *L)
{
    ai_job_t *result = job_allocate(AI_RECORD_RESULT, L, false);
    if (!result) return luaL_error(L, "record result capacity exhausted");
    uint32_t id = result->id;
    const char *error = NULL;
    uint32_t chunk_ms = 10;
    if (!lua_isnoneornil(L, 1)) {
        if (!lua_istable(L, 1)) error = "invalid_argument";
        else {
            lua_getfield(L, 1, "chunk_ms");
            if (!lua_isnil(L, -1)) {
                lua_Integer value = lua_isinteger(L, -1) ? lua_tointeger(L, -1) : 0;
                if (value != 10 && value != 20 && value != 40) error = "invalid_argument";
                else chunk_ms = (uint32_t)value;
            }
            lua_pop(L, 1);
        }
    }
    lua_getglobal(L, "on_record_event");
    bool have_event = lua_isfunction(L, -1); lua_pop(L, 1);
    lua_getglobal(L, "on_record_data");
    bool have_data = lua_isfunction(L, -1); lua_pop(L, 1);
    if (!have_event || !have_data) error = "invalid_argument";
    if (!error && !miniapp_vm_io_allowed(L)) error = "not_active";
    if (!error && (s_recording || s_record_started || s_record_failed || camera_pending())) error = "busy";
    /* Audio arrives from the capture path in bursts while the cloud session
     * is establishing. Keep enough queued 10 ms chunks to absorb that burst
     * without turning normal startup latency into a would_block failure. */
    if (!error && !s_audio_queue) s_audio_queue = xQueueCreate(32, sizeof(ai_audio_chunk_t));
    if (!error && !s_audio_queue) error = "no_memory";
    if (error) {
        job_error(result, error);
        lua_pushinteger(L, id);
        return 1;
    }
    s_record_chunk_samples = (uint16_t)((AI_RECORD_SAMPLE_RATE * chunk_ms) / 1000u);
    s_recording = true; s_record_owner = L; s_record_failed = false; s_record_stop_pending = false;
    s_record_start_tick = xTaskGetTickCount();
    s_record_error[0] = 0; s_record_started = false; s_record_seq = 0; s_record_id = id;
    s_record_offset_samples = 0;
    s_record_feed_events = 0; s_record_feed_samples = 0; s_record_feed_nonzero = 0; s_record_feed_peak = 0;
    lua_pushinteger(L, s_record_id); return 1;
}

static int ai_record_stop(lua_State *L)
{
    lua_Integer id = lua_isinteger(L, 1) ? lua_tointeger(L, 1) : 0;
    if (id <= 0 || id != (lua_Integer)s_record_id || s_record_owner != L) return push_sync_error(L, "invalid_handle");
    if (!s_recording) {
        if (s_record_started || s_record_stop_pending) { lua_pushboolean(L, 1); return 1; }
        return push_sync_error(L, "invalid_state");
    }
    s_recording = false; s_record_stop_pending = true; lua_pushboolean(L, 1); return 1;
}

static int ai_record_cancel(lua_State *L)
{
    lua_Integer value = lua_isinteger(L, 1) ? lua_tointeger(L, 1) : 0;
    uint32_t id = value > 0 && value <= INT32_MAX ? (uint32_t)value : 0;
    ai_job_t *pending = job_find(id);
    if (pending && pending->kind == AI_RECORD_RESULT && pending->owner == L) return ai_cancel(L);
    if ((!s_recording && !s_record_started && !s_record_failed) || id != s_record_id || s_record_owner != L) { lua_pushboolean(L, 0); return 1; }
    s_recording = false; s_record_owner = NULL; s_record_started = false; s_record_stop_pending = false;
    s_record_error[0] = 0; if (s_audio_queue) xQueueReset(s_audio_queue);
    lua_pushboolean(L, 1); return 1;
}

void miniapp_ai_audio_feed_mono(const int16_t *pcm, uint32_t samples)
{
    if (!s_recording || !s_record_started || !s_audio_queue || !pcm || !samples) {
        return;
    }
    uint32_t left = samples;
    uint32_t event_nonzero = 0; uint16_t event_peak = 0;
    for (uint32_t i = 0; i < left; ++i) {
        int32_t sample = pcm[i];
        uint16_t magnitude = (uint16_t)(sample < 0 ? -sample : sample);
        if (magnitude) ++event_nonzero;
        if (magnitude > event_peak) event_peak = magnitude;
    }
    s_record_feed_events++; s_record_feed_samples += left; s_record_feed_nonzero += event_nonzero;
    if (event_peak > s_record_feed_peak) s_record_feed_peak = event_peak;
    if (s_record_feed_events == 1 || (s_record_feed_events % 20U) == 0U) {
        LISA_LOGI("miniapp.ai", "record pcm source=clean events=%u samples=%u nonzero=%u peak=%u queued=%u",
                  (unsigned)s_record_feed_events, (unsigned)s_record_feed_samples,
                  (unsigned)s_record_feed_nonzero, (unsigned)s_record_feed_peak,
                  (unsigned)uxQueueMessagesWaiting(s_audio_queue));
    }
    while (left) {
        ai_audio_chunk_t chunk = {0};
        uint32_t limit = s_record_chunk_samples;
        if (limit > AI_RECORD_MAX_CHUNK_SAMPLES) {
            limit = AI_RECORD_MAX_CHUNK_SAMPLES;
        }
        chunk.samples = left > limit ? (uint16_t)limit : (uint16_t)left;
        /* Gain and noise suppression are applied by the shared speech front end. */
        memcpy(chunk.pcm, pcm, chunk.samples * sizeof(int16_t));
        pcm += chunk.samples; left -= chunk.samples;
        if (xQueueSend(s_audio_queue, &chunk, 0) != pdTRUE) {
            /* Do not silently drop live audio. The Lua task reports the
             * failed terminal event and clears the queued samples. */
            s_record_failed = true;
            s_recording = false;
            snprintf(s_record_error, sizeof(s_record_error), "%s", "no_memory");
            break;
        }
    }
}

bool miniapp_ai_recording_active(void)
{
    /* A capture failure clears s_recording before Lua can deliver the
     * terminal callback. Keep wakeup blocked until that callback has a
     * chance to report the failure and clear the state. */
    return s_recording || s_record_started || s_record_failed;
}

static int ai_vision_describe(lua_State *L)
{
    lua_Integer value = luaL_checkinteger(L, 1);
    uint32_t blob_id = value > 0 ? (uint32_t)value : 0;
    const char *prompt = "描述图片内容";
    size_t prompt_len = strlen(prompt);
    if (!lua_isnoneornil(L, 2)) {
        luaL_checktype(L, 2, LUA_TTABLE);
        lua_getfield(L, 2, "prompt");
        if (!lua_isnil(L, -1)) {
            prompt = luaL_checklstring(L, -1, &prompt_len);
        }
        lua_pop(L, 1);
    }
    ai_blob_t *blob = blob_find(blob_id);
    ai_job_t *job = job_new(AI_VISION, L);
    if (!job) {
        job = job_allocate(AI_VISION, L, false);
        if (!job) return luaL_error(L, "cloud AI result capacity exhausted");
        job_error(job, "busy");
        lua_pushinteger(L, job->id);
        return 1;
    }
    if (!prompt_len || !ai_valid_utf8(prompt, prompt_len)) {
        job_error(job, "invalid_argument");
        lua_pushinteger(L, job->id);
        return 1;
    }
    if (prompt_len >= AI_PROMPT_MAX) {
        job_error(job, "too_large");
        lua_pushinteger(L, job->id);
        return 1;
    }
    memcpy(job->prompt, prompt, prompt_len);
    job->prompt[prompt_len] = '\0';
    if (!blob || !blob->data || !blob->size) {
        job_error(job, "invalid_handle");
        lua_pushinteger(L, job->id);
        return 1;
    }
    job->blob_id = blob_id;
    blob->consumers++;
    if (!ai_cloud_start(job->id)) {
        blob->consumers--;
        job_error(job, "busy");
    }
    lua_pushinteger(L, job->id); return 1;
}

static const char *camera_options(lua_State *L, uint32_t *countdown)
{
    bool manual = true, have_seconds = false;
    lua_Integer seconds = 0;
    *countdown = 0;
    if (lua_isnoneornil(L, 1)) return NULL;
    if (lua_type(L, 1) != LUA_TTABLE) return "invalid_argument";
    lua_pushnil(L);
    while (lua_next(L, 1)) {
        bool valid = false;
        if (lua_type(L, -2) == LUA_TSTRING) {
            size_t n;
            const char *key = lua_tolstring(L, -2, &n);
            valid = (n == 4 && !memcmp(key, "mode", 4)) ||
                    (n == 17 && !memcmp(key, "countdown_seconds", 17));
        }
        lua_pop(L, 1);
        if (!valid) { lua_pop(L, 1); return "invalid_argument"; }
    }
    lua_getfield(L, 1, "mode");
    if (!lua_isnil(L, -1)) {
        size_t n = 0;
        const char *mode = lua_type(L, -1) == LUA_TSTRING ? lua_tolstring(L, -1, &n) : NULL;
        if (mode && n == 9 && !memcmp(mode, "countdown", 9)) manual = false;
        else if (!mode || n != 6 || memcmp(mode, "manual", 6)) {
            lua_pop(L, 1); return "invalid_argument";
        }
    }
    lua_pop(L, 1);
    lua_getfield(L, 1, "countdown_seconds");
    have_seconds = !lua_isnil(L, -1);
    bool integer = lua_isinteger(L, -1);
    if (integer) seconds = lua_tointeger(L, -1);
    lua_pop(L, 1);
    if ((manual && have_seconds) || (!manual && (!integer ||
        seconds < MINIAPP_CAMERA_MIN_COUNTDOWN || seconds > MINIAPP_CAMERA_MAX_COUNTDOWN)))
        return "invalid_argument";
    if (!manual) *countdown = (uint32_t)seconds;
    return NULL;
}

static int ai_camera_capture(lua_State *L)
{
    uint32_t countdown;
    const char *error = camera_options(L, &countdown);
    ai_job_t *job = job_new(AI_CAMERA, L);
    if (!job) {
        job = job_allocate(AI_CAMERA, L, false);
        if (!error) error = "busy";
    }
    if (!job) return luaL_error(L, "camera result capacity exhausted");
    if (!miniapp_vm_io_allowed(L)) error = "not_active";
    if (error) job_error(job, error);
    else if (!miniapp_vm_validating(L) && (s_blob.used || s_recording || s_record_started)) job_error(job, "busy");
    else {
        job->countdown_seconds = countdown;
        job->preview_wait = !countdown;
        if (!miniapp_vm_validating(L)) {
            job->camera_start = xTaskGetTickCount();
            job->camera_clock_started = true;
        }
    }
    lua_pushinteger(L, job->id);
    return 1;
}

static int ai_blob_info(lua_State *L)
{
    lua_Integer id = lua_isinteger(L, 1) ? lua_tointeger(L, 1) : 0;
    ai_blob_t *blob = id > 0 && id <= INT32_MAX ? blob_find((uint32_t)id) : NULL;
    if (!blob || blob->owner != L) return push_query_error(L, "invalid_handle");
    lua_newtable(L); lua_pushinteger(L, blob->size); lua_setfield(L, -2, "size");
    lua_pushinteger(L, blob->width); lua_setfield(L, -2, "width");
    lua_pushinteger(L, blob->height); lua_setfield(L, -2, "height");
    lua_pushstring(L, "image/jpeg"); lua_setfield(L, -2, "content_type"); return 1;
}

static int ai_blob_release(lua_State *L)
{
    lua_Integer id = lua_isinteger(L, 1) ? lua_tointeger(L, 1) : 0;
    ai_blob_t *blob = id > 0 && id <= INT32_MAX ? blob_find((uint32_t)id) : NULL;
    if (!blob || blob->owner != L) return push_sync_error(L, "invalid_handle");
    if (blob->consumers) return push_sync_error(L, "busy");
    image_jpeg_free(blob->data); memset(blob, 0, sizeof(*blob)); lua_pushboolean(L, 1); return 1;
}

/* Keep blob persistence in the miniapp sandbox used by fs.* and
 * storage:// image loading.  Lua strings cannot safely carry a JPEG because
 * the runtime's file API treats them as text, so this small binary helper
 * writes the captured JPEG directly from PSRAM to FATFS. */
static bool ai_storage_relative_valid(const char *relative)
{
    size_t len = relative ? strlen(relative) : 0;
    if (!relative || !len || len > 256 || relative[0] == '/' || relative[len - 1] == '/' ||
        strchr(relative, '\\') || strchr(relative, ':') || !ai_valid_utf8(relative, len)) return false;
    const char *part = relative;
    while (*part) {
        const char *slash = strchr(part, '/');
        size_t length = slash ? (size_t)(slash - part) : strlen(part);
        if (!length || (length == 1 && part[0] == '.') ||
            (length == 2 && part[0] == '.' && part[1] == '.')) return false;
        part = slash ? slash + 1 : part + length;
    }
    return true;
}

static bool ai_storage_path(const char *relative, char *path, size_t capacity)
{
    char app_dir[MINIAPP_APP_DIR_MAX];
    if (!ai_storage_relative_valid(relative) ||
        !miniapp_app_dir_name(s_app_id, app_dir, sizeof(app_dir))) {
        return false;
    }

    int written = snprintf(path, capacity, "/SD:/miniapp/%s/%s", app_dir, relative);
    return written > 0 && (size_t)written < capacity;
}

static int ai_blob_save(lua_State *L)
{
    lua_Integer id = luaL_checkinteger(L, 1);
    const char *relative = luaL_checkstring(L, 2);
    ai_blob_t *blob = id > 0 ? blob_find((uint32_t)id) : NULL;
    char path[MINIAPP_SANDBOX_PATH_MAX];
    if (!blob || !blob->data || !blob->size) return push_sync_error(L, "invalid_handle");
    if (!ai_storage_path(relative, path, sizeof(path))) return push_sync_error(L, "invalid_argument");

    char app_dir[MINIAPP_APP_DIR_MAX];
    char app_path[sizeof("/SD:/miniapp/") + MINIAPP_APP_DIR_MAX];
    if (!miniapp_app_dir_name(s_app_id, app_dir, sizeof(app_dir))) return push_sync_error(L, "invalid_argument");
    int app_written = snprintf(app_path, sizeof(app_path), "/SD:/miniapp/%s", app_dir);
    if (app_written <= 0 || (size_t)app_written >= sizeof(app_path)) return push_sync_error(L, "invalid_argument");
    int rc = lsfs_mkdir("/SD:/miniapp");
    if (rc != 0 && rc != -EEXIST) {
        if (ai_storage_unavailable(rc)) {
            return push_sync_error(L, "storage_unavailable");
        }
        return push_sync_error(L, "io_error");
    }
    rc = lsfs_mkdir(app_path);
    if (rc != 0 && rc != -EEXIST) {
        if (ai_storage_unavailable(rc)) {
            return push_sync_error(L, "storage_unavailable");
        }
        return push_sync_error(L, "io_error");
    }

    struct lsfs_file_t file;
    lsfs_file_t_init(&file);
    rc = lsfs_open(&file, path, LSFS_O_WRITE | LSFS_O_CREATE | LSFS_O_TRUNC);
    if (rc != 0) {
        if (ai_storage_unavailable(rc)) {
            return push_sync_error(L, "storage_unavailable");
        }
        return push_sync_error(L, rc == -ENOSPC ? "storage_full" : "io_error");
    }
    ssize_t written = lsfs_write(&file, blob->data, blob->size);
    int close_rc = lsfs_close(&file);
    if (written != (ssize_t)blob->size || close_rc != 0) {
        if (ai_storage_unavailable(written < 0 ? (int)written : close_rc)) {
            return push_sync_error(L, "storage_unavailable");
        }
        return push_sync_error(L, written == -ENOSPC ? "storage_full" : "io_error");
    }
    lua_pushboolean(L, 1);
    return 1;
}

static int ai_image_load(lua_State *L)
{
    ai_job_t *job = job_new(AI_IMAGE, L);
    if (!job) {
        job = job_allocate(AI_IMAGE, L, false);
        if (!job) return luaL_error(L, "image result capacity exhausted");
        job_error(job, "busy");
        lua_pushinteger(L, job->id);
        return 1;
    }
    if (!miniapp_vm_io_allowed(L)) {
        job_error(job, "not_active");
        lua_pushinteger(L, job->id);
        return 1;
    }
    if (s_image.used) {
        job_error(job, "busy");
        lua_pushinteger(L, job->id);
        return 1;
    }
    if (lua_isinteger(L, 1)) {
        lua_Integer value = lua_tointeger(L, 1);
        ai_blob_t *blob = value > 0 && value <= INT32_MAX ? blob_find((uint32_t)value) : NULL;
        if (!blob || blob->owner != L || !blob->data || !blob->size) {
            job_error(job, "invalid_handle");
            lua_pushinteger(L, job->id);
            return 1;
        }
        if (blob->consumers) {
            job_error(job, "busy");
            lua_pushinteger(L, job->id);
            return 1;
        }
        job->source_blob = true; job->blob_id = blob->id; blob->consumers++;
    } else {
        if (lua_type(L, 1) != LUA_TSTRING) {
            job_error(job, "invalid_argument");
            lua_pushinteger(L, job->id);
            return 1;
        }
        size_t n = 0; const char *url = lua_tolstring(L, 1, &n);
        if (!n || memchr(url, 0, n)) {
            job_error(job, "invalid_argument");
            lua_pushinteger(L, job->id);
            return 1;
        }
        /* The HTTP client's URI buffer is 512 bytes including the terminator, so
         * a longer URL cannot be fetched at all; reject it here instead of letting
         * strncpy() below silently truncate it into a broken request. */
        if (n == 0 || n > MINIAPP_HTTP_MAX_URL_BYTES) {
            job_error(job, "too_large");
            lua_pushinteger(L, job->id);
            return 1;
        }
        if (strncmp(url, "storage://", 10) == 0) {
            const char *relative = url + 10;
            if (!miniapp_app_id_valid(s_app_id) || !ai_storage_relative_valid(relative)) {
                job_error(job, "invalid_argument");
                lua_pushinteger(L, job->id);
                return 1;
            }
        } else if (strncmp(url, "http://", 7) != 0 && strncmp(url, "https://", 8) != 0) {
            job_error(job, "unsupported");
            lua_pushinteger(L, job->id);
            return 1;
        }
        memcpy(job->source, url, n); job->source[n] = 0;
    }
    lua_pushinteger(L, job->id); return 1;
}

/* Reads the frame size from the JPEG headers. The onboard decoder allocates a
 * whole frame before it validates anything, and an allocation failure panics
 * the heap, so the size must be known before the decoder is entered. */
static bool jpeg_frame_size(const uint8_t *data, uint32_t size, uint16_t *width, uint16_t *height)
{
    if (size < 4 || data[0] != 0xFF || data[1] != 0xD8) return false;
    uint32_t pos = 2;
    while (pos + 4 <= size) {
        if (data[pos] != 0xFF) { ++pos; continue; }
        uint8_t marker = data[pos + 1];
        if (marker == 0xFF) { ++pos; continue; }
        /* Standalone markers carry no length field. */
        if (marker == 0x01 || (marker >= 0xD0 && marker <= 0xD9)) { pos += 2; continue; }
        if (marker == 0xDA) return false; /* scan data starts before any SOF */
        uint32_t length = ((uint32_t)data[pos + 2] << 8) | data[pos + 3];
        if (length < 2 || pos + 2 + length > size) return false;
        bool sof = marker >= 0xC0 && marker <= 0xCF &&
                   marker != 0xC4 && marker != 0xC8 && marker != 0xCC;
        if (sof) {
            if (length < 7 || pos + 9 > size) return false;
            uint16_t h = (uint16_t)(((uint16_t)data[pos + 5] << 8) | data[pos + 6]);
            uint16_t w = (uint16_t)(((uint16_t)data[pos + 7] << 8) | data[pos + 8]);
            if (!w || !h) return false;
            *width = w; *height = h;
            return true;
        }
        pos += 2 + length;
    }
    return false;
}

/* The JPEG codec block and its GPDMA channel are shared with the display layer
 * and with photo encoding. Every decode has to take the same lock, otherwise a
 * concurrent UI decode steals the channel and one side only sees a 50 ms DMA
 * timeout. */
static int miniapp_jpeg_decode(const uint8_t *data, uint32_t size, uint8_t *out,
                               uint32_t capacity, uint16_t *width, uint16_t *height)
{
    if (image_jpeg_lock() != 0) {
        return -1;
    }
    int rc = (int)lisa_jpeg_decoder_bounded(data, size, out, capacity, width, height);
    image_jpeg_unlock();
    return rc;
}

/* Proves that the encoded frame will display before it is handed to Lua. The
 * hardware decoder rejects a small but steady share of valid streams, and the
 * only reliable recovery is another shot. "Unavailable" means the scratch
 * buffer could not be allocated: that is not evidence against the frame. */
typedef enum {
    AI_FRAME_VERIFY_OK,
    AI_FRAME_VERIFY_REJECTED,
    AI_FRAME_VERIFY_UNAVAILABLE,
} ai_frame_verify_t;

static ai_frame_verify_t miniapp_jpeg_verify(const uint8_t *data, uint32_t size,
                                             uint16_t width, uint16_t height)
{
    uint32_t pixels = (uint32_t)width * height;
    uint8_t *scratch = heap_caps_aligned_alloc_try(32, pixels * 2U, MALLOC_CAP_DEFAULT | MALLOC_CAP_SPIRAM);
    if (!scratch) {
        return AI_FRAME_VERIFY_UNAVAILABLE;
    }
    uint16_t decoded_w = 0, decoded_h = 0;
    int rc = miniapp_jpeg_decode(data, size, scratch, pixels * 2U, &decoded_w, &decoded_h);
    psram_free(scratch);
    if (rc == -ENOMEM) return AI_FRAME_VERIFY_UNAVAILABLE;
    return rc == 0 ? AI_FRAME_VERIFY_OK : AI_FRAME_VERIFY_REJECTED;
}

static const lv_img_dsc_t *miniapp_load_storage_image(const char *source,
                                                       const char **error)
{
    const char *relative = source + 10;
    char app_dir[MINIAPP_APP_DIR_MAX];
    char path[MINIAPP_SANDBOX_PATH_MAX];
    if (!miniapp_app_dir_name(s_app_id, app_dir, sizeof(app_dir)) ||
        snprintf(path, sizeof(path), "/SD:/miniapp/%s/%s", app_dir, relative) >= (int)sizeof(path)) return NULL;
    struct lsfs_file_t file;
    lsfs_file_t_init(&file);
    int open_rc = lsfs_open(&file, path, LSFS_O_READ);
    if (open_rc != 0) {
        if (ai_storage_unavailable(open_rc)) {
            *error = "storage_unavailable";
        } else {
            *error = "decode_error";
        }
        return NULL;
    }
    /* Size the buffer from the file instead of reserving the whole allowance:
     * a fixed 512 KiB request fragments the heap that the decoder needs. */
    off_t file_size = lsfs_lsize(&file);
    if (file_size <= 0) { lsfs_close(&file); *error = "decode_error"; return NULL; }
    if ((uint64_t)file_size > MINIAPP_IMAGE_MAX_SOURCE_BYTES) {
        lsfs_close(&file); *error = "too_large"; return NULL;
    }
    uint32_t capacity = (uint32_t)file_size;
    /* Both buffers come from PSRAM: the decoder allocates a 1.5 byte/pixel frame
     * of its own while the RGB565 copy exists, which does not fit into the small
     * internal heap. This is the same pathway the display layer uses for JPEGs. */
    uint8_t *jpeg = heap_caps_aligned_alloc_try(
        32, capacity, MALLOC_CAP_DEFAULT | MALLOC_CAP_SPIRAM);
    if (!jpeg) { lsfs_close(&file); *error = "no_memory"; return NULL; }
    ssize_t size = lsfs_read(&file, jpeg, capacity);
    lsfs_close(&file);
    if (size != (ssize_t)capacity) {
        bool unavailable = ai_storage_unavailable(size < 0 ? (int)size : 0);
        psram_free(jpeg);
        if (unavailable) {
            *error = "storage_unavailable";
        } else {
            *error = "decode_error";
        }
        return NULL;
    }
    uint16_t width = 0, height = 0;
    if (!jpeg_frame_size(jpeg, (uint32_t)size, &width, &height)) { psram_free(jpeg); *error = "decode_error"; return NULL; }
    uint32_t pixels = (uint32_t)width * height;
    if (pixels > MINIAPP_IMAGE_MAX_SOURCE_PIXELS) { psram_free(jpeg); *error = "too_large"; return NULL; }
    uint8_t *rgb565 = heap_caps_aligned_alloc_try(
        32, pixels * 2U, MALLOC_CAP_DEFAULT | MALLOC_CAP_SPIRAM);
    if (!rgb565) { psram_free(jpeg); *error = "no_memory"; return NULL; }
    if (miniapp_jpeg_decode(jpeg, (uint32_t)size, rgb565, pixels * 2U, &width, &height) != 0) {
        psram_free(jpeg); psram_free(rgb565); *error = "decode_error"; return NULL;
    }
    psram_free(jpeg);
    s_image.dsc.header.cf = LV_IMG_CF_TRUE_COLOR;
    s_image.dsc.header.w = width; s_image.dsc.header.h = height;
    s_image.dsc.data_size = pixels * 2U; s_image.dsc.data = rgb565;
    s_image.owned_data = rgb565;
    return &s_image.dsc;
}

static const lv_img_dsc_t *miniapp_load_network_image(const char *url, const char **error)
{
    HTTPParameters *params = lv_mem_alloc(sizeof(*params));
    if (!params) { *error = "no_memory"; return NULL; }
    memset(params, 0, sizeof(*params));
    if (strlen(url) >= sizeof(params->Uri)) {
        lv_mem_free(params);
        *error = "too_large";
        return NULL;
    }
    strncpy(params->Uri, url, HTTP_CLIENT_MAX_URL_LENGTH - 1);
    params->HttpVerb = VerbGet;
    params->nTimeout = 15;

    HTTP_CLIENT info = {0};
    int rc = HTTPC_open(params);
    if (rc == 0) rc = HTTPC_request(params, NULL);
    if (rc == 0) rc = HTTPC_get_request_info(params, &info);
    if (rc != 0 || info.HTTPStatusCode != 200) {
        LISA_LOGW("miniapp.ai", "image GET failed rc=%d status=%u", rc, (unsigned)info.HTTPStatusCode);
        if (params) HTTPC_close(params);
        lv_mem_free(params);
        *error = rc == 0 ? "network_error" : "io_error";
        return NULL;
    }
    uint32_t capacity = info.TotalResponseBodyLength;
    if (!capacity) {
        HTTPC_close(params); lv_mem_free(params);
        *error = "decode_error";
        return NULL;
    }
    if (capacity > MINIAPP_IMAGE_MAX_SOURCE_BYTES) {
        LISA_LOGW("miniapp.ai", "image GET too large bytes=%u limit=%u",
                  (unsigned)capacity, (unsigned)MINIAPP_IMAGE_MAX_SOURCE_BYTES);
        HTTPC_close(params); lv_mem_free(params);
        *error = "too_large";
        return NULL;
    }

    uint8_t *jpeg = heap_caps_aligned_alloc_try(
        32, capacity, MALLOC_CAP_DEFAULT | MALLOC_CAP_SPIRAM);
    if (!jpeg) {
        HTTPC_close(params); lv_mem_free(params);
        *error = "no_memory";
        return NULL;
    }
    uint32_t received_total = 0;
    while (received_total < capacity) {
        UINT32 received = 0;
        UINT32 want = capacity - received_total > 4096u ? 4096u : capacity - received_total;
        rc = HTTPC_read(params, jpeg + received_total, want, &received);
        received_total += received;
        /* Some HTTP stacks return EOS together with the final payload. Keep
         * those bytes and only stop on EOS once no payload remains. */
        if (rc == HTTP_CLIENT_EOS) {
            if (received == 0 || received_total >= capacity) break;
            continue;
        }
        if (rc != 0 || received == 0) break;
    }
    HTTPC_close(params);
    lv_mem_free(params);
    if (received_total != capacity) {
        LISA_LOGW("miniapp.ai", "image GET short read rc=%d received=%u expected=%u url=%s",
                  rc, (unsigned)received_total, (unsigned)capacity, url);
        psram_free(jpeg);
        *error = "network_error";
        return NULL;
    }

    uint16_t width = 0, height = 0;
    if (!jpeg_frame_size(jpeg, capacity, &width, &height)) {
        psram_free(jpeg); *error = "decode_error"; return NULL;
    }
    uint32_t pixels = (uint32_t)width * height;
    if (pixels > MINIAPP_IMAGE_MAX_SOURCE_PIXELS) {
        LISA_LOGW("miniapp.ai", "image dimensions too large %ux%u", (unsigned)width, (unsigned)height);
        psram_free(jpeg); *error = "too_large"; return NULL;
    }
    uint8_t *rgb565 = heap_caps_aligned_alloc_try(
        32, pixels * 2U, MALLOC_CAP_DEFAULT | MALLOC_CAP_SPIRAM);
    if (!rgb565) { psram_free(jpeg); *error = "no_memory"; return NULL; }
    if (miniapp_jpeg_decode(jpeg, capacity, rgb565, pixels * 2U, &width, &height) != 0) {
        psram_free(jpeg); psram_free(rgb565); *error = "decode_error"; return NULL;
    }
    psram_free(jpeg);
    s_image.dsc.header.cf = LV_IMG_CF_TRUE_COLOR;
    s_image.dsc.header.w = width; s_image.dsc.header.h = height;
    s_image.dsc.data_size = pixels * 2U; s_image.dsc.data = rgb565;
    s_image.owned_data = rgb565;
    return &s_image.dsc;
}

static int ai_image_release(lua_State *L)
{
    lua_Integer value = lua_isinteger(L, 1) ? lua_tointeger(L, 1) : 0;
    uint32_t id = value > 0 && value <= INT32_MAX ? (uint32_t)value : 0;
    miniapp_ai_image_lock();
    if (!s_image.used || s_image.id != id || s_image.owner != L) {
        miniapp_ai_image_unlock();
        return push_sync_error(L, "invalid_handle");
    }
    miniapp_ai_image_unlock();
    if (miniapp_runtime_image_in_use(L, id)) return push_sync_error(L, "busy");
    miniapp_ai_image_lock();
    if (s_image.blob_id) { ai_blob_t *blob = blob_find(s_image.blob_id); if (blob && blob->consumers) blob->consumers--; }
    if (s_image.owned_data) psram_free(s_image.owned_data);
    if (!s_image.blob_id && s_image.net_dsc) lv_img_net_free((lv_img_dsc_t *)s_image.net_dsc);
    memset(&s_image, 0, sizeof(s_image));
    miniapp_ai_image_unlock();
    lua_pushboolean(L, 1); return 1;
}

static int ai_imagegen_generate(lua_State *L)
{
    size_t n; const char *prompt = luaL_checklstring(L, 1, &n);
    ai_job_t *job = job_new(AI_IMAGEGEN, L);
    if (!job) {
        job = job_allocate(AI_IMAGEGEN, L, false);
        if (!job) return luaL_error(L, "cloud AI result capacity exhausted");
        job_error(job, "busy");
        lua_pushinteger(L, job->id);
        return 1;
    }
    if (!n || n >= AI_PROMPT_MAX || !ai_valid_utf8(prompt, n)) {
        job_error(job, n >= AI_PROMPT_MAX ? "too_large" : "invalid_argument");
        lua_pushinteger(L, job->id);
        return 1;
    }
    job->session = NULL;
    memcpy(job->prompt, prompt, n);
    job->prompt[n] = '\0';
    if (!ai_cloud_start(job->id)) job_error(job, "busy");
    lua_pushinteger(L, job->id); return 1;
}

/* Pushes exactly one table describing the failure. Callers store it as the
 * "error" field of the result table, so a callback keeps its two arguments and
 * pcall never resolves the function slot to the numeric request ID. */
static void push_error(lua_State *L, const char *code)
{
    lua_newtable(L);
    lua_pushstring(L, code); lua_setfield(L, -2, "code");
    lua_pushstring(L, ai_error_message(code)); lua_setfield(L, -2, "message");
}

static void camera_poll(ai_job_t *job)
{
    lua_State *L = job->owner;
    if (job->kind == AI_CAMERA && !job->terminal) {
        TickType_t now = xTaskGetTickCount();
        if (!job->camera_clock_started) {
            job->camera_start = now;
            job->camera_clock_started = true;
        }
        if (now - job->camera_start >= pdMS_TO_TICKS(MINIAPP_CAMERA_TIMEOUT_MS)) {
            camera_job_error(job, "timeout");
        } else if (!job->camera_started) {
            if (s_blob.used || s_recording || s_record_started || button_camera_preview_is_busy()) {
                job_error(job, "busy");
            } else if (!service_camera_is_inited() && service_camera_init() != 0) {
                job_error(job, "io_error");
            } else {
                job->camera_started = true;
                s_camera_request = job->id;
                job->capture_after = job->camera_start + pdMS_TO_TICKS(job->countdown_seconds * 1000U);
            }
        }
        if (!job->terminal && (job->preview_wait || (job->countdown_seconds &&
            (int32_t)(job->capture_after - xTaskGetTickCount()) > 0))) {
            (void)camera_preview_update(job);
            if (!job->terminal) return;
        }
    }
    if (job->kind == AI_CAMERA && !job->terminal) {
        miniapp_ui_camera_present(0, 0);
        camera_stop_owned(job->owner);
        if (s_camera_request == job->id) s_camera_request = 0;
        /* The final full-size capture needs a large contiguous raw buffer.
         * Release the two half-size preview buffers before allocating it,
         * otherwise PSRAM fragmentation can trigger the heap failure hook. */
        camera_preview_release();
        uint16_t width = 0, height = 0;
        if (s_blob.used) {
            camera_job_error(job, "busy");
        } else if (service_camera_get_framesize(&width, &height) != 0 || !width || !height) {
            camera_job_error(job, "io_error");
        } else {
            uint32_t raw_size = (uint32_t)width * height * 2U;
            uint8_t *jpeg = NULL; uint32_t jpeg_size = 0;
            bool oom = false;
            int capture_rc = -1;

            /* Each attempt costs a full capture + encode + verify, and this
             * runs on the Lua task that also serves ticks and input, so the
             * re-shoot budget is bounded in wall time as well as in count. */
            TickType_t re_shoot_started = xTaskGetTickCount();
            for (unsigned attempt = 0; !oom && attempt < AI_CAMERA_ATTEMPTS; ++attempt) {
                if (attempt &&
                    (uint32_t)((xTaskGetTickCount() - re_shoot_started) * portTICK_PERIOD_MS) >
                        AI_CAMERA_RETRY_BUDGET_MS) {
                    break;
                }
                uint8_t *raw = heap_caps_aligned_alloc_try(
                    4, raw_size, MALLOC_CAP_DEFAULT | MALLOC_CAP_SPIRAM);
                if (!raw) {
                    oom = true;
                    break;
                }
                s_camera_owner = job->owner;
                capture_rc = service_camera_capture(raw, raw_size);
                /* The Lua camera API is one-shot: nothing consumes a preview
                 * stream, and an idle stream keeps both frame buffers occupied,
                 * so the next capture would only see stale frames or time out.
                 * Stop as soon as the frame has been copied into raw. */
                camera_stop_owned(job->owner);
                if (capture_rc == 0) {
                    int encode_rc = image_rgb565_to_jpeg_low_memory(
                        raw, raw_size, (int)width, (int)height, &jpeg, &jpeg_size);
                    if (encode_rc != 0) {
                        oom = encode_rc == -ENOMEM;
                        capture_rc = -1;
                    }
                }
                psram_free(raw);
                if (capture_rc != 0) {
                    break;
                }
                ai_frame_verify_t verify = miniapp_jpeg_verify(jpeg, jpeg_size, width, height);
                if (verify != AI_FRAME_VERIFY_REJECTED) {
                    break;
                }
                image_jpeg_free(jpeg);
                jpeg = NULL;
                jpeg_size = 0;
                capture_rc = -1;
            }
            camera_stop_owned(job->owner);
            if (oom) {
                job_error(job, "no_memory");
            } else if (capture_rc != 0) {
                if (jpeg) image_jpeg_free(jpeg);
                job_error(job, "io_error");
            } else {
                if (xTaskGetTickCount() - job->camera_start >= pdMS_TO_TICKS(MINIAPP_CAMERA_TIMEOUT_MS)) {
                    image_jpeg_free(jpeg);
                    job_error(job, "timeout");
                } else if (jpeg_size > MINIAPP_IMAGE_MAX_SOURCE_BYTES) {
                    image_jpeg_free(jpeg);
                    job_error(job, "too_large");
                } else {
                    s_blob.used = true; s_blob.id = s_next_blob_id++; s_blob.owner = job->owner;
                    s_blob.data = jpeg; s_blob.size = jpeg_size;
                    s_blob.width = width; s_blob.height = height;
                    job->blob_id = s_blob.id; job->width = width; job->height = height; job->terminal = true;
                }
            }
        }
    }
}

static void ai_one_shot_deliver(lua_State *L, ai_job_t *job)
{
    const char *cb = job->kind == AI_ASR ? "on_asr_event" : job->kind == AI_VISION ? "on_vision_result" : job->kind == AI_IMAGEGEN ? "on_imagegen_result" : job->kind == AI_IMAGE ? "on_image_result" : "on_camera_result";
    if (job->kind == AI_CAMERA && job->camera_ui_used && job->terminal && !miniapp_ui_camera_restored()) return;
    if (job->kind == AI_CAMERA) cb = "on_camera_result";
    if (job->kind == AI_RECORD_RESULT) cb = "on_record_event";
    if ((job->partial && job->kind == AI_ASR) || job->terminal) {
        /* A failed request must not keep its blob busy while the application
         * is told about it: the error callback is the only place the app can
         * release the blob, and a still-busy blob strands both of them. */
        if (job->terminal && job->error[0]) {
            if (job->kind == AI_VISION) {
                ai_blob_t *blob = blob_find(job->blob_id);
                if (blob && blob->consumers) blob->consumers--;
                job->blob_id = 0;
            }
            if (job->kind == AI_IMAGE && job->source_blob) {
                ai_blob_t *blob = blob_find(job->blob_id);
                if (blob && blob->consumers) blob->consumers--;
                job->source_blob = false;
            }
            LISA_LOGW("miniapp.ai", "%s failed: %s", cb, job->error);
        }
        int fn_pos = lua_gettop(L) + 1;
        lua_getglobal(L, cb);
        if (!lua_isfunction(L, -1)) {
            if (!lua_isnil(L, -1)) luaL_error(L, "%s must be a function", cb);
            lua_pop(L, 1);
            /* One-shot results may omit their callback. Release the
             * request and any native resources instead of consuming a
             * permanent job slot. Streaming ASR is rejected at open. */
            if (job->terminal) {
                if (job->session) session_destroy(job->session);
                if (job->asr) { miniapp_asr_destroy(job->asr); job->asr = NULL; }
                if (job->kind == AI_VISION) { ai_blob_t *blob = blob_find(job->blob_id); if (blob && blob->consumers) blob->consumers--; }
                if (job->kind == AI_IMAGE && job->error[0] && job->source_blob) { ai_blob_t *blob = blob_find(job->blob_id); if (blob && blob->consumers) blob->consumers--; }
                if (job->kind == AI_CAMERA && s_blob.used && s_blob.owner == job->owner && s_blob.id == job->blob_id && !s_blob.consumers) { image_jpeg_free(s_blob.data); memset(&s_blob, 0, sizeof(s_blob)); }
                miniapp_ai_image_lock();
                if (job->kind == AI_IMAGE && !job->error[0] && s_image.used && s_image.owner == job->owner) {
                    if (s_image.blob_id) { ai_blob_t *blob = blob_find(s_image.blob_id); if (blob && blob->consumers) blob->consumers--; }
                    if (s_image.owned_data) psram_free(s_image.owned_data);
                    else if (s_image.net_dsc) lv_img_net_free((lv_img_dsc_t *)s_image.net_dsc);
                    memset(&s_image, 0, sizeof(s_image));
                }
                miniapp_ai_image_unlock();
                memset(job, 0, sizeof(*job));
            }
            return;
        }
        lua_pushinteger(L, job->id); lua_newtable(L);
        if (job->error[0]) {
            push_error(L, job->error);
            lua_setfield(L, -2, "error");
            if (job->kind == AI_ASR) { lua_pushstring(L, "error"); lua_setfield(L, -2, "type"); }
            if (job->kind == AI_RECORD_RESULT) { lua_pushstring(L, "failed"); lua_setfield(L, -2, "state"); }
        }
        else if (job->kind == AI_CAMERA) {
            lua_pushinteger(L, job->blob_id); lua_setfield(L, -2, "blob");
            lua_pushinteger(L, s_blob.size); lua_setfield(L, -2, "size");
            lua_pushinteger(L, job->width); lua_setfield(L, -2, "width");
            lua_pushinteger(L, job->height); lua_setfield(L, -2, "height");
            lua_pushstring(L, "image/jpeg"); lua_setfield(L, -2, "content_type");
        }
        else if (job->kind == AI_IMAGEGEN) { lua_pushstring(L, job->url); lua_setfield(L, -2, "url"); lua_pushstring(L, "image/jpeg"); lua_setfield(L, -2, "content_type"); }
        else if (job->kind == AI_IMAGE) { lua_pushinteger(L, s_image.id); lua_setfield(L, -2, "image"); lua_pushinteger(L, s_image.dsc.header.w); lua_setfield(L, -2, "width"); lua_pushinteger(L, s_image.dsc.header.h); lua_setfield(L, -2, "height"); }
        else {
            lua_pushstring(L, job->text); lua_setfield(L, -2, "text");
            if (job->kind == AI_ASR) {
                lua_pushstring(L, job->terminal ? "final" : "partial"); lua_setfield(L, -2, "type");
                if (job->terminal) {
                    lua_pushstring(L, job->asr_reason[0] ? job->asr_reason : "end_of_input"); lua_setfield(L, -2, "reason");
                } else {
                    lua_pushinteger(L, job->partial_seq++); lua_setfield(L, -2, "seq");
                }
            } else { lua_pushstring(L, "result"); lua_setfield(L, -2, "type"); }
        }
        /* A callback takes exactly two values. A stray value would shift the
         * function slot and make Lua "call" an integer, which surfaces as a
         * misleading "attempt to call a number value" instead of the result. */
        int wanted = fn_pos + 2;
        if (lua_checkstack(L, 4) && lua_gettop(L) < wanted) lua_settop(L, wanted);
        else if (lua_gettop(L) > wanted) {
            LISA_LOGW("miniapp.ai", "%s left %d extra stack values", cb, lua_gettop(L) - wanted);
            lua_settop(L, wanted);
        }
        /* Retire before entering Lua: the callback may immediately reuse
         * this slot, and the old ID must already be invalid. */
        uint32_t delivered_id = job->id;
        uint32_t text_len = strlen(job->text);
        job->partial = false;
        if (job->terminal) {
            if (job->session) session_destroy(job->session);
            if (job->asr) miniapp_asr_destroy(job->asr);
            memset(job, 0, sizeof(*job));
        }
        miniapp_runtime_callback_budget(L);
        int cb_rc = lua_pcall(L, 2, 0, 0);
        if (cb_rc != LUA_OK) {
            const char *msg = lua_tostring(L, -1);
            luaL_traceback(L, L, msg ? msg : "unknown", 1);
            const char *trace = lua_tostring(L, -1);
            LISA_LOGE("miniapp.ai", "callback %s failed: %s", cb, trace ? trace : (msg ? msg : "unknown"));
            lua_error(L);
        } else {
            LISA_LOGI("miniapp.ai", "callback %s delivered id=%u text_len=%u",
                      cb, (unsigned)delivered_id, (unsigned)text_len);
        }
    }
}

static void camera_interrupt(lua_State *owner)
{
    for (unsigned i = 0; i < AI_MAX_JOBS; ++i) {
        ai_job_t *job = &s_jobs[i];
        if (job->used && job->owner == owner && job->kind == AI_CAMERA && !job->terminal)
            camera_job_error(job, "interrupted");
    }
}

void miniapp_ai_poll(lua_State *L, bool frozen)
{
    if (frozen) {
        camera_interrupt(L);
        if (s_recording || s_record_started) {
            s_recording = false;
            s_record_failed = true;
            s_record_stop_pending = true;
            snprintf(s_record_error, sizeof(s_record_error), "%s", "interrupted");
            if (s_audio_queue) xQueueReset(s_audio_queue);
        }
        return;
    }
    if (s_recording && !s_record_failed &&
        (uint32_t)((xTaskGetTickCount() - s_record_start_tick) * portTICK_PERIOD_MS) >= AI_RECORD_MAX_DURATION_MS) {
        s_recording = false;
        s_record_failed = true;
        s_record_stop_pending = true;
        snprintf(s_record_error, sizeof(s_record_error), "%s", "timeout");
        if (s_audio_queue) xQueueReset(s_audio_queue);
    }
    ai_audio_chunk_t chunk;
    /* Queue overflow is a terminal condition. The contract forbids delivering
     * any queued data after failed/no_memory, so discard it before dispatch. */
    if (s_record_failed && s_audio_queue) xQueueReset(s_audio_queue);
    if (s_recording && !s_record_started) {
        lua_getglobal(L, "on_record_event");
        if (lua_isfunction(L, -1)) {
            lua_pushinteger(L, s_record_id); lua_newtable(L);
            lua_pushstring(L, "recording"); lua_setfield(L, -2, "state");
            lua_newtable(L); lua_pushstring(L, "pcm_s16le"); lua_setfield(L, -2, "encoding");
            lua_pushinteger(L, 16000); lua_setfield(L, -2, "sample_rate");
            lua_pushinteger(L, 1); lua_setfield(L, -2, "channels");
            lua_pushboolean(L, 1); lua_setfield(L, -2, "noise_suppressed");
            lua_setfield(L, -2, "format");
            if (lua_pcall(L, 2, 0, 0) != LUA_OK) lua_pop(L, 1);
        } else lua_pop(L, 1);
        s_record_started = true;
    }
    while (s_audio_queue && xQueueReceive(s_audio_queue, &chunk, 0) == pdTRUE) {
        /* Audio delivery is owned by the Lua on_record_data callback. The
         * callback forwards each chunk through asr.write(); sending it here
         * as well would duplicate every PCM block and can back up the queue. */
        if (s_record_started && !s_record_failed) {
            lua_getglobal(L, "on_record_data");
            if (lua_isfunction(L, -1)) {
                uint32_t seq = s_record_seq++;
                lua_pushinteger(L, s_record_id);
                lua_pushlstring(L, (const char *)chunk.pcm, chunk.samples * sizeof(int16_t));
                lua_newtable(L);
                lua_pushinteger(L, seq); lua_setfield(L, -2, "seq");
                lua_pushinteger(L, s_record_offset_samples); lua_setfield(L, -2, "offset_samples");
                s_record_offset_samples += chunk.samples;
                if (lua_pcall(L, 3, 0, 0) != LUA_OK) lua_pop(L, 1);
            } else lua_pop(L, 1);
        }
    }
    if (!s_recording && (s_record_started || s_record_stop_pending) && s_audio_queue && uxQueueMessagesWaiting(s_audio_queue) == 0) {
        lua_getglobal(L, "on_record_event");
        if (lua_isfunction(L, -1)) {
            lua_pushinteger(L, s_record_id); lua_newtable(L);
            lua_pushstring(L, s_record_failed ? "failed" : "stopped"); lua_setfield(L, -2, "state");
            if (s_record_failed) { push_error(L, s_record_error[0] ? s_record_error : "service_error"); lua_setfield(L, -2, "error"); }
            if (lua_pcall(L, 2, 0, 0) != LUA_OK) lua_pop(L, 1);
        } else lua_pop(L, 1);
        ai_job_t *record_job = job_find(s_record_id);
        if (record_job && record_job->kind == AI_RECORD_RESULT && record_job->owner == L) memset(record_job, 0, sizeof(*record_job));
        s_record_started = false;
        s_record_owner = NULL;
        s_record_failed = false;
        s_record_stop_pending = false;
        s_record_error[0] = 0;
    }
    for (unsigned i = 0; i < AI_MAX_JOBS; ++i) {
        ai_job_t *job = &s_jobs[i];
        bool eligible = false;
        ai_kind_t kind = AI_ASR;
        bool asr_active = false;
        uint32_t id = 0;
        if (s_lock && xSemaphoreTake(s_lock, portMAX_DELAY) == pdTRUE) {
            eligible = job->used && !job->cancelled && job->owner == L;
            if (eligible) {
                kind = job->kind;
                asr_active = kind == AI_ASR && job->asr != NULL;
                id = job->id;
            }
            xSemaphoreGive(s_lock);
        }
        if (!eligible) continue;
        if (kind == AI_ASR || kind == AI_VISION || kind == AI_IMAGEGEN) {
            if (asr_active) ai_asr_timeout(id);
            ai_cloud_snapshot_t snapshot;
            if (ai_cloud_snapshot(L, job, &snapshot)) {
                if (snapshot.terminal) ai_cloud_job_release(snapshot.id);
                ai_cloud_deliver(L, &snapshot);
            }
            continue;
        }
        if (job->kind == AI_ASR && job->ready && !job->ready_sent) {
            lua_getglobal(L, "on_asr_event");
            if (lua_isfunction(L, -1)) { lua_pushinteger(L, job->id); lua_newtable(L); lua_pushstring(L, "ready"); lua_setfield(L, -2, "type"); if (lua_pcall(L, 2, 0, 0) != LUA_OK) lua_pop(L, 1); } else lua_pop(L, 1);
            job->ready_sent = true;
        }
        if (job->kind == AI_CAMERA) camera_poll(job);
        if (job->kind == AI_IMAGE && !job->terminal) {
            const lv_img_dsc_t *dsc = NULL;
            const char *image_error = "decode_error";
            if (job->source_blob) {
                ai_blob_t *blob = blob_find(job->blob_id);
                uint16_t width = 0, height = 0;
                uint8_t *rgb565 = NULL;
                if (blob && jpeg_frame_size(blob->data, blob->size, &width, &height)) {
                    uint32_t pixels = (uint32_t)width * height;
                    /* 相机 Blob 若直接挂 LV_IMG_CF_RAW，LVGL 的 RAW 解码通道输出的
                     * 像素格式与屏幕不一致（颜色错乱）；统一自行解码成 RGB565，
                     * 与 storage:// 和网络图片走同一条显示路径。 */
                    if (pixels && pixels <= MINIAPP_IMAGE_MAX_SOURCE_PIXELS) {
                        rgb565 = heap_caps_aligned_alloc_try(
                            32, pixels * 2U, MALLOC_CAP_DEFAULT | MALLOC_CAP_SPIRAM);
                        if (!rgb565) image_error = "no_memory";
                    }
                    if (rgb565) {
                        int rc = miniapp_jpeg_decode(blob->data, blob->size, rgb565,
                                                     pixels * 2U, &width, &height);
                        if (rc != 0) {
                            if (rc == -ENOMEM) image_error = "no_memory";
                            psram_free(rgb565);
                            rgb565 = NULL;
                        }
                    }
                    if (rgb565) {
                        memset(&s_image, 0, sizeof(s_image));
                        s_image.dsc.header.cf = LV_IMG_CF_TRUE_COLOR;
                        s_image.dsc.header.w = width;
                        s_image.dsc.header.h = height;
                        s_image.dsc.data = rgb565;
                        s_image.dsc.data_size = (uint32_t)width * height * 2U;
                        s_image.owned_data = rgb565;
                        s_image.id = s_next_image_id++; if (!s_image.id) s_image.id = s_next_image_id++;
                        s_image.used = true; s_image.owner = job->owner; s_image.blob_id = blob->id; dsc = &s_image.dsc;
                    }
                }
            } else if (strncmp(job->source, "storage://", 10) == 0) dsc = miniapp_load_storage_image(job->source, &image_error);
            else dsc = miniapp_load_network_image(job->source, &image_error);
            if (dsc) {
                if (!s_image.used) {
                    s_image.used = true; s_image.owner = job->owner;
                    s_image.id = s_next_image_id++; if (!s_image.id) s_image.id = s_next_image_id++;
                    s_image.dsc = *dsc;
                    if (strncmp(job->source, "storage://", 10) == 0) {
                        s_image.net_dsc = NULL;
                        snprintf(s_image.storage_path, sizeof(s_image.storage_path), "%s", job->source + 10);
                    } else {
                        s_image.net_dsc = dsc;
                    }
                }
                job->terminal = true;
            }
            else job_error(job, image_error);
        }
        if (job->kind == AI_IMAGEGEN && job->terminal && !job->error[0] && !job->url[0]) {
            job_error(job, "service_error");
        }
        ai_one_shot_deliver(L, job);
    }
}

void miniapp_ai_cancel_all(lua_State *owner)
{
    ai_job_t *camera = job_find(s_camera_request);
    bool close_camera = !owner || (camera && camera->owner == owner);
    for (unsigned i = 0; i < AI_MAX_JOBS; ++i) {
        session_t *session = NULL;
        miniapp_asr_t *asr = NULL;
        ai_kind_t kind = AI_ASR;
        uint32_t blob_id = 0;
        bool pending_image_blob = false;
        if (s_lock && xSemaphoreTake(s_lock, portMAX_DELAY) == pdTRUE) {
            ai_job_t *job = &s_jobs[i];
            if (job->used && (!owner || job->owner == owner)) {
                session = job->session;
                asr = job->asr;
                kind = job->kind;
                blob_id = job->blob_id;
                pending_image_blob = kind == AI_IMAGE && job->source_blob &&
                    !(job->terminal && !job->error[0]);
                job->cancelled = true;
                job->session = NULL;
                job->asr = NULL;
                memset(job, 0, sizeof(*job));
            }
            xSemaphoreGive(s_lock);
        }
        if (session) { session_cancel(session); session_destroy(session); }
        if (asr) { miniapp_asr_cancel(asr); miniapp_asr_destroy(asr); }
        if (kind == AI_VISION || pending_image_blob) {
            ai_blob_t *blob = blob_find(blob_id);
            if (blob && blob->consumers) blob->consumers--;
        }
    }
    if (!owner || s_record_owner == owner) {
        s_recording = false;
        s_record_owner = NULL;
        s_record_started = false;
        s_record_failed = false;
        s_record_stop_pending = false;
        s_record_error[0] = 0;
        if (s_audio_queue) xQueueReset(s_audio_queue);
    }
    miniapp_ai_image_lock();
    if (s_image.used && (!owner || s_image.owner == owner)) {
        if (s_image.blob_id) { ai_blob_t *blob = blob_find(s_image.blob_id); if (blob && blob->consumers) blob->consumers--; }
        if (s_image.owned_data) psram_free(s_image.owned_data);
        else if (s_image.net_dsc) lv_img_net_free((lv_img_dsc_t *)s_image.net_dsc);
        memset(&s_image, 0, sizeof(s_image));
    }
    miniapp_ai_image_unlock();
    if (close_camera) {
        s_camera_request = 0;
        miniapp_ui_camera_present(0, 0);
        camera_preview_release();
    }
    if (s_blob.used && (!owner || s_blob.owner == owner) && !s_blob.consumers) { image_jpeg_free(s_blob.data); memset(&s_blob, 0, sizeof(s_blob)); }
    /* Never leave the sensor streaming after the owning instance is gone. */
    camera_stop_owned(owner);
}

void miniapp_ai_register(lua_State *L)
{
    if (!s_image_lock) s_image_lock = xSemaphoreCreateMutex();
    if (!s_image_lock) {
        luaL_error(L, "cannot create image lock");
        return;
    }
 #if defined(CONFIG_LISA_AUDIO_DEVICE)
    lua_newtable(L); lua_pushcfunction(L, ai_asr_open); lua_setfield(L, -2, "open");
    lua_pushcfunction(L, ai_asr_write); lua_setfield(L, -2, "write");
    lua_pushcfunction(L, ai_asr_finish); lua_setfield(L, -2, "finish");
    lua_pushcfunction(L, ai_cancel); lua_setfield(L, -2, "cancel"); lua_setglobal(L, "asr");
 #endif
 #if MINIAPP_HAS_CAMERA
    lua_newtable(L); lua_pushcfunction(L, ai_vision_describe); lua_setfield(L, -2, "describe");
    lua_pushcfunction(L, ai_cancel); lua_setfield(L, -2, "cancel"); lua_setglobal(L, "vision");
 #endif
    lua_newtable(L); lua_pushcfunction(L, ai_imagegen_generate); lua_setfield(L, -2, "generate");
    lua_pushcfunction(L, ai_cancel); lua_setfield(L, -2, "cancel"); lua_setglobal(L, "imagegen");
#if MINIAPP_HAS_CAMERA
    lua_newtable(L); lua_pushcfunction(L, ai_camera_capture); lua_setfield(L, -2, "capture");
    lua_pushcfunction(L, ai_camera_cancel); lua_setfield(L, -2, "cancel"); lua_setglobal(L, "camera");
    lua_newtable(L); lua_pushcfunction(L, ai_blob_info); lua_setfield(L, -2, "info");
    lua_pushcfunction(L, ai_blob_release); lua_setfield(L, -2, "release");
    lua_pushcfunction(L, ai_blob_save); lua_setfield(L, -2, "save"); lua_setglobal(L, "blob");
#endif
 #if defined(CONFIG_LISA_AUDIO_DEVICE)
    lua_newtable(L); lua_pushcfunction(L, ai_record_start); lua_setfield(L, -2, "start");
    lua_pushcfunction(L, ai_record_stop); lua_setfield(L, -2, "stop");
    lua_pushcfunction(L, ai_record_cancel); lua_setfield(L, -2, "cancel"); lua_setglobal(L, "record");
 #endif
 #if MINIAPP_HAS_SCREEN
    lua_newtable(L); lua_pushcfunction(L, ai_image_load); lua_setfield(L, -2, "load");
    lua_pushcfunction(L, ai_image_cancel); lua_setfield(L, -2, "cancel");
    lua_pushcfunction(L, ai_image_release); lua_setfield(L, -2, "release"); lua_setglobal(L, "image");
 #endif
}
