#include "netease_music_state.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>

#include "kv_user.h"
#include "lsc.h"
#include "cJSON.h"
#include "sysheap.h"
#include "FreeRTOS.h"
#include "task.h"
#include "timers.h"

#define KV_NETEASE_ACCESS "user.music.netease.access_token"
#define KV_NETEASE_REFRESH "user.music.netease.refresh_token"
#define KV_NETEASE_EXPIRE "user.music.netease.expire"
#define KV_NETEASE_EXPIRE_LEGACY "user.music.netease.expire_seconds"
#define KV_NETEASE_LOGIN_URL "user.netease.login.url"
#define KV_NETEASE_LOGIN_KEY "user.netease.login.key"
#define KV_NETEASE_LOGIN_EXPIRE "user.netease.login.expire"

/* Serialize credential writes without holding a critical section over flash
 * I/O. A generation also prevents a late background refresh from restoring
 * credentials after a new login/clear. */
static bool token_store_busy;
static uint32_t token_generation;
static bool token_refresh_busy;
static bool token_refresh_queued;
static TimerHandle_t token_refresh_timer;

static int netease_music_token_store(const char *access_token, const char *refresh_token,
                                     uint32_t expire_seconds, const uint32_t *expected_generation)
{
    char expire[16];
    struct timeval now;
    if (!access_token || !refresh_token || !access_token[0] || !refresh_token[0] ||
        strlen(access_token) >= NETEASE_ACCESS_TOKEN_MAX ||
        strlen(refresh_token) >= NETEASE_REFRESH_TOKEN_MAX) return -1;
    taskENTER_CRITICAL();
    if (token_store_busy || (expected_generation && *expected_generation != token_generation)) {
        taskEXIT_CRITICAL();
        return -1;
    }
    token_store_busy = true;
    ++token_generation;
    taskEXIT_CRITICAL();
    gettimeofday(&now, NULL);
    uint64_t expiry = (uint64_t)now.tv_sec + expire_seconds;
    snprintf(expire, sizeof(expire), "%llu", (unsigned long long)expiry);
    int result = -1;
    if (lisa_kv_set_string(KV_NETEASE_ACCESS, access_token) == 0 &&
        lisa_kv_set_string(KV_NETEASE_REFRESH, refresh_token) == 0)
        result = lisa_kv_set_string(KV_NETEASE_EXPIRE, expire);
    taskENTER_CRITICAL();
    token_store_busy = false;
    taskEXIT_CRITICAL();
    return result;
}

int netease_music_token_save(const char *access_token, const char *refresh_token,
                             uint32_t expire_seconds)
{
    return netease_music_token_store(access_token, refresh_token, expire_seconds, NULL);
}

int netease_music_token_clear(void)
{
    taskENTER_CRITICAL();
    if (token_store_busy) {
        taskEXIT_CRITICAL();
        return -1;
    }
    token_store_busy = true;
    ++token_generation;
    taskEXIT_CRITICAL();
    /* Deleting a missing key is the normal first-login state on EasyFlash.
     * Keep this operation idempotent so login can always proceed to QR code
     * presentation when no local token has ever been stored. */
    (void)lisa_kv_del(KV_NETEASE_ACCESS);
    (void)lisa_kv_del(KV_NETEASE_REFRESH);
    (void)lisa_kv_del(KV_NETEASE_EXPIRE);
    (void)lisa_kv_del(KV_NETEASE_EXPIRE_LEGACY);
    taskENTER_CRITICAL();
    token_store_busy = false;
    taskEXIT_CRITICAL();
    return 0;
}

int netease_music_login_pending_save(const char *qrcode_url, const char *uni_key,
                                     uint64_t deadline)
{
    char expire[24];
    if (!qrcode_url || !qrcode_url[0] || strlen(qrcode_url) >= NETEASE_LOGIN_URL_MAX ||
        !uni_key || !uni_key[0] || strlen(uni_key) >= NETEASE_LOGIN_KEY_MAX ||
        deadline == 0) return -1;
    snprintf(expire, sizeof(expire), "%llu", (unsigned long long)deadline);
    if (lisa_kv_set_string(KV_NETEASE_LOGIN_URL, qrcode_url) != 0 ||
        lisa_kv_set_string(KV_NETEASE_LOGIN_KEY, uni_key) != 0 ||
        lisa_kv_set_string(KV_NETEASE_LOGIN_EXPIRE, expire) != 0) {
        netease_music_login_pending_clear();
        return -1;
    }
    return 0;
}

void netease_music_login_pending_clear(void)
{
    (void)lisa_kv_del(KV_NETEASE_LOGIN_URL);
    (void)lisa_kv_del(KV_NETEASE_LOGIN_KEY);
    (void)lisa_kv_del(KV_NETEASE_LOGIN_EXPIRE);
}

bool netease_music_login_pending_get(char *qrcode_url, size_t url_size,
                                     char *uni_key, size_t key_size,
                                     uint64_t *deadline)
{
    char *url = NULL, *key = NULL, *expire = NULL;
    bool ok = false;
    if (!qrcode_url || !uni_key || url_size == 0 || key_size == 0) return false;
    qrcode_url[0] = uni_key[0] = '\0';
    if (deadline) *deadline = 0;
    if (lisa_kv_get_string(KV_NETEASE_LOGIN_URL, &url) != 0 ||
        lisa_kv_get_string(KV_NETEASE_LOGIN_KEY, &key) != 0 ||
        lisa_kv_get_string(KV_NETEASE_LOGIN_EXPIRE, &expire) != 0 ||
        !url || !key || !expire || !url[0] || !key[0] || !expire[0] ||
        strlen(url) >= url_size || strlen(key) >= key_size) goto out;
    {
        char *end = NULL;
        uint64_t value = strtoull(expire, &end, 10);
        if (!value || !end || *end || expire[0] == '-') goto out;
        if (deadline) *deadline = value;
    }
    strcpy(qrcode_url, url);
    strcpy(uni_key, key);
    ok = true;
out:
    if (url) lisa_kv_free(url);
    if (key) lisa_kv_free(key);
    if (expire) lisa_kv_free(expire);
    return ok;
}

bool netease_music_token_get(char *access_token, size_t access_size,
                             char *refresh_token, size_t refresh_size,
                             uint32_t *expire_seconds)
{
    char *access = NULL, *refresh = NULL, *expire = NULL;
    bool ok = false;
    if (!access_token || !refresh_token || access_size == 0 || refresh_size == 0) return false;
    access_token[0] = refresh_token[0] = '\0';
    if (expire_seconds) *expire_seconds = 0;
    taskENTER_CRITICAL();
    bool writing = token_store_busy;
    uint32_t generation = token_generation;
    taskEXIT_CRITICAL();
    if (writing) return false;
    if (lisa_kv_get_string(KV_NETEASE_ACCESS, &access) != 0 ||
        lisa_kv_get_string(KV_NETEASE_REFRESH, &refresh) != 0 ||
        !access || !refresh || !access[0] || !refresh[0] ||
        strlen(access) >= access_size || strlen(refresh) >= refresh_size) goto out;
    strcpy(access_token, access);
    strcpy(refresh_token, refresh);
    if (expire_seconds && lisa_kv_get_string(KV_NETEASE_EXPIRE, &expire) != 0)
        (void)lisa_kv_get_string(KV_NETEASE_EXPIRE_LEGACY, &expire);
    if (expire_seconds && expire) {
        struct timeval now;
        uint64_t expiry = strtoull(expire, NULL, 10);
        gettimeofday(&now, NULL);
        *expire_seconds = expiry > (uint64_t)now.tv_sec ?
            (uint32_t)(expiry - (uint64_t)now.tv_sec) : 0;
        if (*expire_seconds == 0) goto out;
    }
    ok = true;
out:
    if (access) lisa_kv_free(access);
    if (refresh) lisa_kv_free(refresh);
    if (expire) lisa_kv_free(expire);
    taskENTER_CRITICAL();
    bool changed = token_store_busy || generation != token_generation;
    taskEXIT_CRITICAL();
    if (changed) {
        access_token[0] = refresh_token[0] = '\0';
        if (expire_seconds) *expire_seconds = 0;
        ok = false;
    }
    return ok;
}

static int netease_music_refresh(void);
static void netease_music_refresh_schedule(void);

/* Refresh synchronously on the first caller after the locally stored
 * access-token deadline has passed.  The refresh implementation reads the
 * credentials without applying that deadline so the refresh token remains
 * usable after access-token expiry. */
const char *netease_music_access_token(void)
{
    static char access[NETEASE_ACCESS_TOKEN_MAX];
    char refresh[NETEASE_REFRESH_TOKEN_MAX];
    uint32_t expire_seconds = 0;
    bool valid = netease_music_token_get(access, sizeof(access), refresh, sizeof(refresh),
                                         &expire_seconds);
    if (valid) return access[0] ? access : NULL;
    if (!refresh[0] || netease_music_refresh() != 0) {
        access[0] = '\0';
        return NULL;
    }
    (void)netease_music_token_get(access, sizeof(access), refresh, sizeof(refresh), NULL);
    return access[0] ? access : NULL;
}

const char *lsc_get_nlu_custom_netease_access_token(void)
{
    /* This hook runs synchronously while audio_send builds the start frame.
     * It must never execute HTTP or wait for the refresh worker. */
    static char access[NETEASE_ACCESS_TOKEN_MAX];
    char refresh[NETEASE_REFRESH_TOKEN_MAX];
    uint32_t remaining = 0;
    bool valid = netease_music_token_get(access, sizeof(access), refresh, sizeof(refresh), &remaining);
    if (refresh[0] && remaining <= 60) netease_music_refresh_schedule();
    return valid && access[0] ? access : NULL;
}

static bool netease_response_token_expired(const char *json)
{
    cJSON *root = cJSON_Parse(json);
    cJSON *code = root ? cJSON_GetObjectItem(root, "code") : NULL;
    if (!code && root) {
        cJSON *data = cJSON_GetObjectItem(root, "data");
        code = data ? cJSON_GetObjectItem(data, "code") : NULL;
    }
    bool expired = cJSON_IsNumber(code) && code->valueint == 1406;
    cJSON_Delete(root);
    return expired;
}

static uint32_t netease_refresh_expire_seconds(uint64_t value)
{
    struct timeval now;
    gettimeofday(&now, NULL);
    /* Haike responses have used both a duration and an absolute timestamp. */
    if (value > 100000000000ULL) value /= 1000ULL;
    if (value > (uint64_t)now.tv_sec + 86400ULL)
        return value > (uint64_t)now.tv_sec ? (uint32_t)(value - now.tv_sec) : 0;
    return (uint32_t)value;
}

static int netease_music_refresh(void)
{
    taskENTER_CRITICAL();
    if (token_refresh_busy || token_store_busy) {
        taskEXIT_CRITICAL();
        return -1;
    }
    token_refresh_busy = true;
    uint32_t generation = token_generation;
    taskEXIT_CRITICAL();
    /* Keep HTTP buffers private to each refresh, off the worker's stack. */
    struct refresh_buffers {
        char access[NETEASE_ACCESS_TOKEN_MAX];
        char refresh[NETEASE_REFRESH_TOKEN_MAX];
        char signed_url[1024];
        char response[2048];
    } *buffers = lisa_mem_calloc(1, sizeof(*buffers));
    cJSON *request = NULL, *root = NULL;
    char *encoded = NULL;
    int result = -1;
    if (!buffers) goto cleanup;
    if (!netease_music_token_get(buffers->access, sizeof(buffers->access),
                                buffers->refresh, sizeof(buffers->refresh), NULL) ||
        !buffers->refresh[0]) goto cleanup;
    request = cJSON_CreateObject();
    if (!request || !cJSON_AddStringToObject(request, "refreshToken", buffers->refresh))
        goto cleanup;
    encoded = cJSON_PrintUnformatted(request);
    cJSON_Delete(request);
    request = NULL;
    if (!encoded || strlen(encoded) >= NETEASE_REFRESH_TOKEN_MAX + 128) goto cleanup;
    if (
        lsc_netease_sign_url("/openapi/music/basic/user/oauth2/token/refresh/v2",
                             encoded, NULL, buffers->signed_url, sizeof(buffers->signed_url)) != 0 ||
        lsc_netease_get_json(buffers->signed_url, buffers->response, sizeof(buffers->response)) != 0)
        goto cleanup;
    root = cJSON_Parse(buffers->response);
    cJSON *data = root ? cJSON_GetObjectItem(root, "data") : NULL;
    cJSON *at = data ? cJSON_GetObjectItem(data, "accessToken") : NULL;
    cJSON *rt = data ? cJSON_GetObjectItem(data, "refreshToken") : NULL;
    cJSON *et = data ? cJSON_GetObjectItem(data, "expiresTime") : NULL;
    if (cJSON_IsString(at) && at->valuestring[0] && cJSON_IsString(rt) &&
        rt->valuestring[0] && cJSON_IsNumber(et)) {
        uint32_t seconds = netease_refresh_expire_seconds((uint64_t)et->valuedouble);
        if (seconds > 0)
            result = netease_music_token_store(at->valuestring, rt->valuestring, seconds, &generation);
    }
cleanup:
    cJSON_Delete(request);
    cJSON_Delete(root);
    cJSON_free(encoded);
    lisa_mem_free(buffers);
    /* Transport/allocation failures do not invalidate the refresh token.
     * Keep it for a later attempt; never erase a newer login's credentials. */
    taskENTER_CRITICAL();
    token_refresh_busy = false;
    taskEXIT_CRITICAL();
    return result;
}

static void netease_music_refresh_worker(void *unused)
{
    (void)unused;
    char access[NETEASE_ACCESS_TOKEN_MAX], refresh[NETEASE_REFRESH_TOKEN_MAX];
    uint32_t remaining = 0;
    (void)netease_music_token_get(access, sizeof(access), refresh, sizeof(refresh), &remaining);
    /* A login or another caller may have refreshed credentials since this
     * task was queued. Recheck before starting a redundant request. */
    if (refresh[0] && remaining <= 60) (void)netease_music_refresh();
    taskENTER_CRITICAL();
    token_refresh_queued = false;
    taskEXIT_CRITICAL();
    vTaskDelete(NULL);
}

static void netease_music_refresh_schedule(void)
{
    char access[NETEASE_ACCESS_TOKEN_MAX], refresh[NETEASE_REFRESH_TOKEN_MAX];
    uint32_t remaining = 0;
    (void)netease_music_token_get(access, sizeof(access), refresh, sizeof(refresh), &remaining);
    if (!refresh[0] || remaining > 60) return;
    taskENTER_CRITICAL();
    bool busy = token_refresh_queued || token_refresh_busy;
    if (!busy) token_refresh_queued = true;
    taskEXIT_CRITICAL();
    if (busy) return;
    if (xTaskCreate(netease_music_refresh_worker, "netease.refresh", 2048, NULL, 3, NULL) != pdPASS) {
        taskENTER_CRITICAL();
        token_refresh_queued = false;
        taskEXIT_CRITICAL();
    }
}

static void netease_music_refresh_timer_cb(TimerHandle_t timer)
{
    (void)timer;
    netease_music_refresh_schedule();
}

int netease_music_token_maintenance_start(void)
{
    /* Cloud auth is delivered on voice.ebus; only queue network work here.
     * Refresh one minute early so normal session starts can use a valid token. */
    if (!token_refresh_timer) {
        token_refresh_timer = xTimerCreate("netease.refresh", pdMS_TO_TICKS(30000), pdTRUE,
                                           NULL, netease_music_refresh_timer_cb);
        if (!token_refresh_timer) return -1;
        if (xTimerStart(token_refresh_timer, 0) != pdPASS) {
            xTimerDelete(token_refresh_timer, 0);
            token_refresh_timer = NULL;
            return -1;
        }
    }
    netease_music_refresh_schedule();
    return 0;
}

int netease_music_get_json(const char *opi_cmd, const char *biz_content,
                           char *json, size_t json_size)
{
    char signed_url[1024];
    const char *access = netease_music_access_token();
    if (!opi_cmd || !biz_content || !json || json_size < 2 || !access ||
        lsc_netease_sign_url(opi_cmd, biz_content, access, signed_url, sizeof(signed_url)) != 0 ||
        lsc_netease_get_json(signed_url, json, json_size) != 0) return -1;
    if (!netease_response_token_expired(json)) return 0;
    if (netease_music_refresh() != 0) return -1;
    access = netease_music_access_token();
    return access &&
           lsc_netease_sign_url(opi_cmd, biz_content, access, signed_url, sizeof(signed_url)) == 0 &&
           lsc_netease_get_json(signed_url, json, json_size) == 0 ? 0 : -1;
}
