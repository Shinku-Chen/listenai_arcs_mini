#include "miniapp_asr.h"

#include "cJSON.h"
#include "lisa_log.h"
#include "lisa_mem.h"
#include "lisa_websocket.h"
#include "lisa_time.h"
#include "lsc.h"
#include "lisa_kv.h"
#include "FreeRTOS.h"
#include "semphr.h"

#include <stdio.h>
#include <string.h>

#define TAG "miniapp.asr"
#define MINIAPP_ASR_PATH "/v1/miniapp/asr"
#define MINIAPP_ASR_PORT "80"
#define MINIAPP_ASR_TIMEOUT 10
#define MINIAPP_ASR_REQUEST_TIMEOUT_MS 60000U
#define MINIAPP_ASR_IDLE_TIMEOUT_MS 30000U

struct miniapp_asr {
    lisa_ws_t *ws;
    SemaphoreHandle_t state_lock;
    char path[64];
    char host[96];
    char port[16];
    char scheme[8];
    char auth[768];
    uint32_t rid;
    bool interim;
    bool vad;
    bool started;
    bool finishing;
    bool terminal;
    volatile uint32_t created_ms;
    volatile uint32_t connected_ms;
    volatile uint32_t last_rx_ms;
    miniapp_asr_event_cb_t cb;
    void *user;
};

static bool asr_rx_begin(miniapp_asr_t *asr)
{
    bool accepted = false;
    if (!asr || !asr->state_lock) return false;
    xSemaphoreTake(asr->state_lock, portMAX_DELAY);
    if (!asr->terminal) {
        asr->last_rx_ms = lisa_os_get_tick_ms();
        accepted = true;
    }
    xSemaphoreGive(asr->state_lock);
    return accepted;
}

static bool asr_mark_terminal(miniapp_asr_t *asr)
{
    bool changed = false;
    if (!asr || !asr->state_lock) return false;
    xSemaphoreTake(asr->state_lock, portMAX_DELAY);
    if (!asr->terminal) {
        asr->terminal = true;
        changed = true;
    }
    xSemaphoreGive(asr->state_lock);
    return changed;
}

static bool asr_is_started(miniapp_asr_t *asr)
{
    bool started = false;
    if (!asr || !asr->state_lock) return false;
    xSemaphoreTake(asr->state_lock, portMAX_DELAY);
    started = asr->started && !asr->terminal;
    xSemaphoreGive(asr->state_lock);
    return started;
}

static const char *asr_host(void)
{
    int mode = 0;
    (void)lisa_kv_get_int("user.device_mode", &mode);
    if (mode == 1) return "staging-api.listenai.com";
    if (mode == 2) return "integration-api.listenai.com";
    return "api.listenai.com";
}

static void asr_event(miniapp_asr_t *asr, miniapp_asr_event_t event,
                      const char *text, bool final, const char *error)
{
    if (asr && asr->cb) asr->cb(asr, event, text, final, error, asr->user);
}

static const char *asr_error_code(const cJSON *code)
{
    if (!cJSON_IsString(code) || !code->valuestring || !code->valuestring[0]) return "service_error";
    if (!strcmp(code->valuestring, "403") || !strcmp(code->valuestring, "OUT_OF_LIMIT") ||
        !strcmp(code->valuestring, "quota_exceeded")) return "quota_exceeded";
    if (!strcmp(code->valuestring, "401")) return "auth_error";
    return code->valuestring;
}

static char *asr_start_frame(miniapp_asr_t *asr)
{
    cJSON *root = cJSON_CreateObject();
    cJSON *params = root ? cJSON_AddObjectToObject(root, "params") : NULL;
    cJSON *props = params ? cJSON_AddObjectToObject(params, "asr_properties") : NULL;
    cJSON *custom = params ? cJSON_AddObjectToObject(params, "custom") : NULL;
    if (!root || !params || !props || !custom) {
        cJSON_Delete(root);
        return NULL;
    }
    cJSON_AddStringToObject(root, "action", "start");
    cJSON_AddStringToObject(params, "data_type", "audio");
    cJSON_AddStringToObject(params, "aue", "raw");
    cJSON_AddStringToObject(props, "audio_gain", "1.0");
    if (!asr->vad) {
        cJSON_AddStringToObject(props, "evad", "0");
        cJSON_AddStringToObject(props, "svad", "0");
    }
    {
        char rid[16];
        snprintf(rid, sizeof(rid), "%u", (unsigned)asr->rid);
        cJSON_AddStringToObject(custom, "rid", rid);
    }
    char *frame = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    return frame;
}

static void asr_data_cb(lisa_ws_data_t *data)
{
    miniapp_asr_t *asr = data ? (miniapp_asr_t *)data->user : NULL;
    if (!asr || !data || data->type != LISA_WS_TEXT || !data->buf || !data->len || !asr_rx_begin(asr)) return;

    cJSON *root = cJSON_ParseWithLength((const char *)data->buf, data->len);
    if (!root) {
        LISA_LOGW(TAG, "invalid ASR JSON len=%u", (unsigned)data->len);
        return;
    }
    cJSON *action = cJSON_GetObjectItem(root, "action");
    if (cJSON_IsString(action) && action->valuestring) {
        LISA_LOGI(TAG, "rx action=%s len=%u", action->valuestring, (unsigned)data->len);
        if (!strcmp(action->valuestring, "started")) {
            xSemaphoreTake(asr->state_lock, portMAX_DELAY);
            asr->started = true;
            xSemaphoreGive(asr->state_lock);
            asr_event(asr, MINIAPP_ASR_STARTED, NULL, false, NULL);
        } else if (!strcmp(action->valuestring, "finish")) {
            if (asr_mark_terminal(asr)) asr_event(asr, MINIAPP_ASR_FINISHED, NULL, true, NULL);
        } else if (!strcmp(action->valuestring, "error")) {
            cJSON *code = cJSON_GetObjectItem(root, "code");
            if (asr_mark_terminal(asr)) asr_event(asr, MINIAPP_ASR_ERROR, NULL, true, asr_error_code(code));
        }
    }
    cJSON *payload = cJSON_GetObjectItem(root, "data");
    cJSON *sub = payload ? cJSON_GetObjectItem(payload, "sub") : NULL;
    if (cJSON_IsString(sub) && sub->valuestring && !strcmp(sub->valuestring, "iat")) {
        char *details = cJSON_PrintUnformatted(payload);
        if (details) {
            LISA_LOGI(TAG, "iat: %.768s", details);
            cJSON_free(details);
        }
        cJSON *text = cJSON_GetObjectItem(payload, "text");
        cJSON *last = cJSON_GetObjectItem(payload, "is_last");
        bool final = cJSON_IsTrue(last);
        if (cJSON_IsString(text) && text->valuestring && (asr->interim || final)) {
            asr_event(asr, MINIAPP_ASR_TEXT, text->valuestring, final, NULL);
        }
        bool finishing = false;
        xSemaphoreTake(asr->state_lock, portMAX_DELAY);
        finishing = asr->finishing && !asr->terminal;
        xSemaphoreGive(asr->state_lock);
        if (final && finishing) {
            /* Some servers send the final IAT result before the finish frame. */
            asr_event(asr, MINIAPP_ASR_FINISHED, NULL, true, NULL);
        }
    }
    cJSON_Delete(root);
}

static void asr_event_cb(lisa_ws_event_t *event)
{
    miniapp_asr_t *asr = event ? (miniapp_asr_t *)event->user : NULL;
    if (!asr || !event) return;
    if (event->what == LISA_WS_ON_CONNECTED) {
        xSemaphoreTake(asr->state_lock, portMAX_DELAY);
        asr->connected_ms = lisa_os_get_tick_ms();
        asr->last_rx_ms = asr->connected_ms;
        xSemaphoreGive(asr->state_lock);
        LISA_LOGI(TAG, "connected host=%s path=%s", asr->host, asr->path);
        char *frame = asr_start_frame(asr);
        if (!frame || lisa_ws_send_text(asr->ws, (const uint8_t *)frame) != LISA_WS_OK) {
            if (frame) cJSON_free(frame);
            if (asr_mark_terminal(asr)) asr_event(asr, MINIAPP_ASR_ERROR, NULL, true, "network_error");
            return;
        }
        cJSON_free(frame);
    } else if (event->what == LISA_WS_ON_DISCONNECTED && asr_mark_terminal(asr)) {
        LISA_LOGW(TAG, "disconnected before terminal");
        asr_event(asr, MINIAPP_ASR_ERROR, NULL, true, "network_error");
    }
}

miniapp_asr_t *miniapp_asr_create(bool interim, bool vad,
                                  miniapp_asr_event_cb_t cb, void *user)
{
    const char *token = get_lsc_jwt_token();
    if (!token || !token[0] || !cb) return NULL;
    miniapp_asr_t *asr = lisa_mem_calloc(1, sizeof(*asr));
    if (!asr) return NULL;
    asr->interim = interim;
    asr->vad = vad;
    asr->cb = cb;
    asr->user = user;
    asr->state_lock = xSemaphoreCreateMutex();
    if (!asr->state_lock) {
        lisa_mem_free(asr);
        return NULL;
    }
    asr->created_ms = lisa_os_get_tick_ms();
    asr->rid = (uint32_t)(lisa_os_get_tick_ms() ^ (uintptr_t)asr);
    if (!asr->rid) asr->rid = 1;
    snprintf(asr->path, sizeof(asr->path), "%s", MINIAPP_ASR_PATH);
    snprintf(asr->host, sizeof(asr->host), "%s", asr_host());
    snprintf(asr->port, sizeof(asr->port), "%s", MINIAPP_ASR_PORT);
    snprintf(asr->scheme, sizeof(asr->scheme), "%s", "ws");
    int auth_len = snprintf(asr->auth, sizeof(asr->auth), "\r\nAuthorization: Bearer %s", token);
    if (auth_len < 0 || (size_t)auth_len >= sizeof(asr->auth)) {
        vSemaphoreDelete(asr->state_lock);
        lisa_mem_free(asr);
        return NULL;
    }

    lisa_ws_request_t req = {0};
    req.scheme = (uint8_t *)asr->scheme;
    req.host = (uint8_t *)asr->host;
    req.path = (uint8_t *)asr->path;
    req.port = (uint8_t *)asr->port;
    req.timeout = MINIAPP_ASR_TIMEOUT;
    req.extra_header = asr->auth;
    req.user = asr;
    req.on_event = asr_event_cb;
    req.on_data = asr_data_cb;
    asr->ws = lisa_ws_init(&req);
    if (!asr->ws) {
        vSemaphoreDelete(asr->state_lock);
        lisa_mem_free(asr);
        return NULL;
    }
    LISA_LOGI(TAG, "created host=%s path=%s interim=%d vad=%d", asr->host, asr->path,
              asr->interim, asr->vad);
    return asr;
}

int miniapp_asr_start(miniapp_asr_t *asr)
{
    if (!asr || !asr->ws || !asr->state_lock) return -1;
    xSemaphoreTake(asr->state_lock, portMAX_DELAY);
    bool terminal = asr->terminal;
    xSemaphoreGive(asr->state_lock);
    if (terminal) return -1;
    return lisa_ws_connect(asr->ws) == LISA_WS_OK ? 0 : -1;
}

int miniapp_asr_write(miniapp_asr_t *asr, const uint8_t *data, uint32_t size)
{
    if (!asr || !asr->ws || !asr->state_lock || !data || !size || !asr_is_started(asr)) return -1;
    return lisa_ws_send_binary(asr->ws, data, size) == LISA_WS_OK ? 0 : -1;
}

int miniapp_asr_finish(miniapp_asr_t *asr)
{
    if (!asr || !asr->ws || !asr->state_lock || !asr_is_started(asr)) return -1;
    xSemaphoreTake(asr->state_lock, portMAX_DELAY);
    asr->finishing = true;
    xSemaphoreGive(asr->state_lock);
    return lisa_ws_send_text(asr->ws, (const uint8_t *)"{\"action\":\"end\"}") == LISA_WS_OK ? 0 : -1;
}

int miniapp_asr_cancel(miniapp_asr_t *asr)
{
    if (!asr || !asr->ws || !asr->state_lock || !asr_mark_terminal(asr)) return -1;
    (void)lisa_ws_send_text(asr->ws, (const uint8_t *)"{\"action\":\"cancel\"}");
    return 0;
}

bool miniapp_asr_expired(miniapp_asr_t *asr)
{
    if (!asr || !asr->state_lock) return false;
    uint32_t now = lisa_os_get_tick_ms();
    xSemaphoreTake(asr->state_lock, portMAX_DELAY);
    bool terminal = asr->terminal;
    uint32_t start = asr->connected_ms ? asr->connected_ms : asr->created_ms;
    uint32_t last = asr->last_rx_ms ? asr->last_rx_ms : start;
    bool started = asr->started;
    xSemaphoreGive(asr->state_lock);
    if (terminal) return false;
    if ((uint32_t)(now - start) >= MINIAPP_ASR_REQUEST_TIMEOUT_MS) return true;
    return started && (uint32_t)(now - last) >= MINIAPP_ASR_IDLE_TIMEOUT_MS;
}

void miniapp_asr_destroy(miniapp_asr_t *asr)
{
    if (!asr) return;
    (void)asr_mark_terminal(asr);
    if (asr->ws) {
        (void)lisa_ws_disconnect(asr->ws);
        (void)lisa_ws_cleanup(asr->ws);
    }
    vSemaphoreDelete(asr->state_lock);
    lisa_mem_free(asr);
}
