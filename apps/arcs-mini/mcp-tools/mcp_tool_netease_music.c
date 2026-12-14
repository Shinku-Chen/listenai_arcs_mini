#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <sys/time.h>
#include "FreeRTOS.h"
#include "task.h"

#include "cJSON.h"
#include "lisa_log.h"
#include "lsc.h"
#include "mcp.h"
#include "netease_music_state.h"
#include "mcp_tool_netease_music.h"
#include "sysheap.h"
#include "voice_msg.h"
#include "app_tone.h"
#include "tone.h"
#include "voice_player/tone_control/voice_player_tone.h"

#define NETEASE_LOGIN "ls.built_in.login_netease_music"
#define NETEASE_PLAY "ls.built_in.play_netease_music"
#define NETEASE_SOURCE 1

enum {
    /* Login QR guidance (010) is spoken by cloud TTS, not a local tone.
     * ROMFS tone IDs are the numeric prefixes of the audio filenames. */
    NETEASE_TONE_SUCCESS = TONE_ID_11,
    NETEASE_TONE_ERROR = TONE_ID_12,
};

static const char *NETEASE_SUCCESS_TEXT = "网易云音乐登录成功，现在可以告诉我你想听的歌啦";
static const char *NETEASE_ERROR_TEXT = "网易云音乐登录出了点问题，请稍后再试";

static void netease_play_tone(uint16_t id)
{
    char *url = app_tone_get_url(id);
    if (url) voice_player_play_prompt_tone_url(url);
}

static cJSON *text_result(const char *name, const char *text, bool error)
{
    cJSON *result = mcp_tool_call_result_create(name);
    cJSON *content = result ? cJSON_CreateArray() : NULL;
    cJSON *item = content ? cJSON_CreateObject() : NULL;
    if (!result || !content || !item) { cJSON_Delete(result); cJSON_Delete(content); cJSON_Delete(item); return NULL; }
    cJSON_AddStringToObject(item, "type", "text");
    cJSON_AddStringToObject(item, "text", text);
    cJSON_AddItemToArray(content, item);
    cJSON_AddItemToObject(result, "content", content);
    cJSON_AddBoolToObject(result, "isError", error);
    return result;
}

static cJSON *login_structured_result(const char *name, const char *text, bool error,
                                      const char *field_name, const char *field_value)
{
    if (!field_name || !field_value || !field_value[0]) return NULL;
    cJSON *result = text_result(name, text, error);
    cJSON *structured = result ? cJSON_CreateObject() : NULL;
    if (!result || !structured || !cJSON_AddStringToObject(structured, field_name, field_value)) {
        cJSON_Delete(result);
        cJSON_Delete(structured);
        return NULL;
    }
    cJSON_AddItemToObject(result, "structuredContent", structured);
    return result;
}

static cJSON *login_success_result(const char *name, const char *access_token)
{
    return login_structured_result(name, "网易云音乐登录成功", false, "access_token", access_token);
}

static cJSON *login_error_result(const char *name, const char *text, const char *error_code)
{
    return login_structured_result(name, text, true, "error_code", error_code);
}

static cJSON *login_list(const char *name)
{
    cJSON *tool = mcp_tool_list_info_create_default(name, "展示网易云音乐登录二维码并保存扫码登录令牌");
    if (!tool) return NULL;
    mcp_tool_info_add_property(tool, "qrcode_url", "登录短链地址", "string", 1);
    mcp_tool_info_add_property(tool, "uni_key", "海克扫码轮询键", "string", 1);
    mcp_tool_info_add_property(tool, "expire_seconds", "二维码有效期秒数", "integer", 1);
    return tool;
}

/* Allowlisted field names and numeric status codes only: never dump values
 * from token, message, URL or unknown fields, even on an error response. */
static const char *login_diag_key(const char *key)
{
    static const char *keys[] = {"data", "result", "code", "ret", "status", "error",
        "message", "msg", "accessToken", "refreshToken", "expireTime", "expiresTime"};
    for (unsigned i = 0; key && i < sizeof(keys) / sizeof(keys[0]); ++i)
        if (strcmp(key, keys[i]) == 0) return keys[i];
    return "other";
}

static void login_diag_node(const cJSON *node, const char *path, unsigned depth, unsigned *budget)
{
    if (!node || !*budget) return;
    --*budget;
    const char *type = cJSON_IsObject(node) ? "object" : cJSON_IsArray(node) ? "array" :
        cJSON_IsString(node) ? "string" : cJSON_IsNumber(node) ? "number" :
        cJSON_IsBool(node) ? "bool" : "null";
    const char *key = login_diag_key(node->string);
    bool status = !strcmp(key, "code") || !strcmp(key, "ret") || !strcmp(key, "status");
    if (status && cJSON_IsNumber(node)) {
        LOGW("netease response %s type=%s value=%d", path, type, node->valueint);
    } else if (status && cJSON_IsString(node) && node->valuestring[0] &&
               strlen(node->valuestring) <= 9 && strspn(node->valuestring, "0123456789") == strlen(node->valuestring)) {
        LOGW("netease response %s type=%s value=%s", path, type, node->valuestring);
    } else {
        LOGW("netease response %s type=%s size=%u", path, type,
             cJSON_IsString(node) ? (unsigned)strlen(node->valuestring) :
             (cJSON_IsObject(node) || cJSON_IsArray(node)) ? (unsigned)cJSON_GetArraySize(node) : 0);
    }
    if (depth >= 3 || (!cJSON_IsObject(node) && !cJSON_IsArray(node))) return;
    for (const cJSON *child = node->child; child && *budget; child = child->next) {
        char next[96];
        snprintf(next, sizeof(next), "%s.%s", path, cJSON_IsArray(node) ? "item" : login_diag_key(child->string));
        login_diag_node(child, next, depth + 1, budget);
    }
}

static void login_diag_response(const cJSON *root)
{
    unsigned budget = 24;
    if (!root) { LOGW("netease response invalid JSON"); return; }
    login_diag_node(root, "root", 0, &budget);
}

/* Temporary Haike diagnostics: print the complete response for non-success
 * login states so the upstream error message can be identified. Never dump a
 * successful 803 response because it contains access/refresh tokens. */
static void login_diag_raw_response(const char *response, const cJSON *root)
{
    if (!response || !response[0] || !root) return;
    const cJSON *ret = cJSON_GetObjectItemCaseSensitive(root, "ret");
    const cJSON *data = cJSON_GetObjectItemCaseSensitive(root, "data");
    const cJSON *code = data ? cJSON_GetObjectItemCaseSensitive(data, "code") : NULL;
    int ret_value = cJSON_IsNumber(ret) ? ret->valueint : 0;
    int code_value = cJSON_IsNumber(code) ? code->valueint : -1;
    if (ret_value != 0 || code_value != 803)
        LOGW("netease haike response received: len=%u ret=%d code=%d",
             (unsigned)strlen(response), ret_value, code_value);
}

static const char *login_error_category(const cJSON *root)
{
    const cJSON *msg = cJSON_GetObjectItemCaseSensitive(root, "msg");
    if (!cJSON_IsString(msg)) msg = cJSON_GetObjectItemCaseSensitive(root, "message");
    if (!cJSON_IsString(msg)) return "unspecified";
    /* Exact generic phrases only; arbitrary server messages may contain secrets. */
    static const char *generic[] = {"系统内部错误", "系统错误", "系统异常", "服务异常", "参数错误", "参数异常", "Internal Server Error"};
    for (unsigned i = 0; i < sizeof(generic) / sizeof(generic[0]); ++i)
        if (!strcmp(msg->valuestring, generic[i])) return generic[i];
    return "redacted";
}

static bool login_busy;
static volatile bool login_cancelled;
static volatile bool login_discard_pending;
static bool login_background;
/* Owned by the worker after the foreground request queues a handoff. The
 * old worker must finish its in-flight request before new KV is written. */
static cJSON *login_replacement;
static bool login_wakeup_subscribed;
static bool login_close_subscribed;

static void netease_login_on_wakeup(void *unused, uint32_t msg_id, void *data,
                                    uint32_t len, void *user_data);
static void netease_login_on_page_close(void *unused, uint32_t msg_id, void *data,
                                        uint32_t len, void *user_data);

static void netease_login_subscribe_events(void)
{
    if (!login_wakeup_subscribed &&
        voice_msg_sub(VOICE_MSG_WAKEUP_KEYWORD, netease_login_on_wakeup, NULL) == 0)
        login_wakeup_subscribed = true;
    if (!login_close_subscribed && voice_msg_sub(VOICE_MSG_CLOUD_NETEASE_LOGIN_CANCEL,
                      netease_login_on_page_close, NULL) == 0)
        login_close_subscribed = true;
}

static void netease_login_on_wakeup(void *unused, uint32_t msg_id, void *data,
                                    uint32_t len, void *user_data)
{
    (void)unused;
    (void)msg_id;
    (void)data;
    (void)len;
    (void)user_data;
    if (login_busy && !login_background) {
        login_cancelled = true;
        LOGW("netease login cancelled by wakeup");
    }
}

static void netease_login_on_page_close(void *unused, uint32_t msg_id, void *data,
                                        uint32_t len, void *user_data)
{
    (void)unused;
    (void)msg_id;
    (void)data;
    (void)len;
    (void)user_data;
    if (login_busy && !login_background && !login_cancelled) {
        login_discard_pending = true;
        login_cancelled = true;
        LOGW("netease login cancelled by QR page close");
    }
}

static uint64_t login_now_seconds(void)
{
    struct timeval now;
    gettimeofday(&now, NULL);
    return (uint64_t)now.tv_sec;
}

static uint32_t login_lifetime_seconds(const cJSON *expire)
{
    if (!cJSON_IsNumber(expire) || expire->valueint <= 0) return 300;
    return expire->valueint > 300 ? 300 : (uint32_t)expire->valueint;
}

static bool login_expired(uint64_t deadline, TickType_t started, TickType_t lifetime)
{
    return login_now_seconds() >= deadline || (TickType_t)(xTaskGetTickCount() - started) >= lifetime;
}

static void login_poll_delay(uint64_t deadline, TickType_t started, TickType_t lifetime)
{
    for (int ms = 0; ms < 3000 && !login_cancelled && !login_expired(deadline, started, lifetime); ms += 100)
        vTaskDelay(pdMS_TO_TICKS(100));
}

static cJSON *login_run(const char *id, const char *name, cJSON *args,
                        bool *terminal, const char **ui_message)
{
    (void)id;
    *terminal = false;
    if (ui_message) *ui_message = NETEASE_ERROR_TEXT;
    const cJSON *short_url = mcp_tool_call_args_get(args, "qrcode_url");
    const cJSON *uni_key = mcp_tool_call_args_get(args, "uni_key");
    const cJSON *expire = mcp_tool_call_args_get(args, "expire_seconds");
    bool resume_pending = cJSON_IsTrue(mcp_tool_call_args_get(args, "resume_pending"));
    const cJSON *saved_deadline = mcp_tool_call_args_get(args, "login_deadline");
    uint64_t deadline = cJSON_IsString(saved_deadline) ? strtoull(saved_deadline->valuestring, NULL, 10) :
                        login_now_seconds() + login_lifetime_seconds(expire);
    const char *url = cJSON_IsString(short_url) ? short_url->valuestring : NULL;
    if ((!resume_pending && (!url || !url[0])) ||
        !cJSON_IsString(uni_key) || !uni_key->valuestring[0]) {
        if (ui_message) *ui_message = "网易云登录参数无效";
        return login_error_result(name, "网易云登录参数无效", "INVALID_PARAMS");
    }
    if (login_cancelled) {
        *terminal = login_discard_pending;
        if (ui_message) *ui_message = "已退出网易云扫码登录";
        return login_error_result(name, "已退出网易云扫码登录", "QR_EXPIRED");
    }
    if (login_now_seconds() >= deadline) {
        *terminal = true;
        if (ui_message) *ui_message = "";
        return login_error_result(name, "二维码已过期", "QR_EXPIRED");
    }
    if (!resume_pending) {
        if (netease_music_token_clear() != 0) {
            if (ui_message) *ui_message = "网易云音乐登录状态清理失败，请稍后再试";
            return login_error_result(name, "网易云音乐登录状态清理失败，请稍后再试", "QR_POLL_FAILED");
        }
        cJSON *payload = cJSON_CreateObject();
        if (!payload) return NULL;
        cJSON_AddStringToObject(payload, "url", url);
        cJSON_AddStringToObject(payload, "err_code", "NeteaseLogin");
        char *serialized = cJSON_PrintUnformatted(payload);
        if (serialized) { voice_msg_pub(VOICE_MSG_CLOUD_SHOW_QRCODE, serialized, strlen(serialized) + 1); cJSON_free(serialized); }
        cJSON_Delete(payload);
    }
    {
        int last_code = 801;
        int failures = 0;
        TickType_t started = xTaskGetTickCount();
        uint64_t now = login_now_seconds();
        uint64_t remaining = deadline > now ? deadline - now : 0;
        TickType_t lifetime = pdMS_TO_TICKS((remaining > 300 ? 300 : remaining) * 1000);
        for (int i = 0; !login_expired(deadline, started, lifetime); ++i) {
            if (login_cancelled) {
                *terminal = login_discard_pending;
                if (ui_message) *ui_message = "已退出网易云扫码登录";
                return login_error_result(name, "已退出网易云扫码登录", "QR_EXPIRED");
            }
            char biz[256], signed_url[1024], response[2048] = {0};
            cJSON *poll = cJSON_CreateObject();
            if (!poll) return NULL;
            cJSON_AddStringToObject(poll, "key", uni_key->valuestring);
            char *encoded = cJSON_PrintUnformatted(poll);
            cJSON_Delete(poll);
            if (!encoded) return NULL;
            if (strlen(encoded) >= sizeof(biz)) {
                cJSON_free(encoded);
                if (ui_message) *ui_message = "网易云登录参数过长";
                return login_error_result(name, "网易云登录参数过长", "INVALID_PARAMS");
            }
            strcpy(biz, encoded);
            cJSON_free(encoded);
            int sign_rc = lsc_netease_sign_url("/openapi/music/basic/oauth2/device/login/qrcode/get",
                                     biz, NULL, signed_url, sizeof(signed_url));
            if (login_cancelled) {
                *terminal = login_discard_pending;
                if (ui_message) *ui_message = "已退出网易云扫码登录";
                return login_error_result(name, "已退出网易云扫码登录", "QR_EXPIRED");
            }
            if (login_expired(deadline, started, lifetime)) break;
            int query_rc = sign_rc == 0 ? lsc_netease_get_json(signed_url, response, sizeof(response)) : -1;
            if (login_cancelled) {
                *terminal = login_discard_pending;
                if (ui_message) *ui_message = "已退出网易云扫码登录";
                return login_error_result(name, "已退出网易云扫码登录", "QR_EXPIRED");
            }
            if (sign_rc == 0 && query_rc == 0) {
                cJSON *root = cJSON_Parse(response);
                login_diag_raw_response(response, root);
                cJSON *ret = root ? cJSON_GetObjectItemCaseSensitive(root, "ret") : NULL;
                int business_ret = 0;
                bool valid_ret = !ret || (cJSON_IsNumber(ret) && ret->valuedouble == ret->valueint);
                if (cJSON_IsNumber(ret)) business_ret = ret->valueint;
                if (cJSON_IsString(ret) && ret->valuestring[0] && strlen(ret->valuestring) <= 9 &&
                    strspn(ret->valuestring, "0123456789") == strlen(ret->valuestring)) {
                    valid_ret = true;
                    for (const char *digit = ret->valuestring; *digit; ++digit)
                        business_ret = business_ret * 10 + (*digit - '0');
                }
                if (!valid_ret || business_ret != 0) {
                    ++failures;
                    login_diag_response(root);
                    LOGW("netease login business error: ret=%d valid=%d category=%s consecutive=%d",
                         business_ret, valid_ret, login_error_category(root), failures);
                    cJSON_Delete(root);
                    /* Haike currently returns ret=500 even before a scan. Keep
                     * polling for the full QR lifetime so a transient/upstream
                     * error does not make the device exit after 25 seconds. */
                    if (valid_ret && business_ret == 500) {
                        login_poll_delay(deadline, started, lifetime);
                        continue;
                    }

                    netease_play_tone(NETEASE_TONE_ERROR);
                    if (ui_message) *ui_message = NETEASE_ERROR_TEXT;
                    return login_error_result(name, NETEASE_ERROR_TEXT, "QR_POLL_FAILED");
                }
                cJSON *data = root ? cJSON_GetObjectItem(root, "data") : NULL;
                cJSON *code = data ? cJSON_GetObjectItem(data, "code") : NULL;
                /* Haike returns the QR state as `status` in the live API;
                 * accept `code` as well for older/test responses. */
                if (!cJSON_IsNumber(code)) code = data ? cJSON_GetObjectItem(data, "status") : NULL;
                if (!cJSON_IsNumber(code) || code->valueint < 800 || code->valueint > 804) {
                    login_diag_response(root);
                    LOGW("netease login invalid response: json=%d data=%d code=%d",
                         root != NULL, cJSON_IsObject(data), cJSON_IsNumber(code) ? code->valueint : -1);
                    cJSON_Delete(root);

                    if (ui_message) *ui_message = NETEASE_ERROR_TEXT;
                    return login_error_result(name, NETEASE_ERROR_TEXT, "QR_POLL_FAILED");
                }
                failures = 0;
                last_code = code->valueint;
                LOGW("netease login poll=%d status=%d", i + 1, last_code);
                if (last_code == 800 || last_code == 804) {
                    *terminal = true;
                    cJSON_Delete(root);

                    if (last_code == 800) {
                        if (ui_message) *ui_message = "";
                        return login_error_result(name, "二维码已过期", "QR_EXPIRED");
                    }
                    netease_play_tone(NETEASE_TONE_ERROR);
                    if (ui_message) *ui_message = NETEASE_ERROR_TEXT;
                    return login_error_result(name, NETEASE_ERROR_TEXT, "QR_POLL_FAILED");
                }
                if (last_code == 803) {
                    /* Haike may return tokens directly under data or nested
                     * under data.accessToken. Accept both response shapes. */
                    cJSON *token_obj = cJSON_GetObjectItem(data, "accessToken");
                    cJSON *at = cJSON_IsObject(token_obj) ?
                        cJSON_GetObjectItem(token_obj, "accessToken") : token_obj;
                    cJSON *rt = cJSON_GetObjectItem(data, "refreshToken");
                    if (!cJSON_IsString(rt) && cJSON_IsObject(token_obj))
                        rt = cJSON_GetObjectItem(token_obj, "refreshToken");
                    cJSON *et = cJSON_GetObjectItem(data, "expireTime");
                    if (!cJSON_IsNumber(et) && cJSON_IsObject(token_obj))
                        et = cJSON_GetObjectItem(token_obj, "expireTime");
                    if (cJSON_IsString(at) && cJSON_IsString(rt) &&
                        netease_music_token_save(at->valuestring, rt->valuestring,
                            cJSON_IsNumber(et) ? (uint32_t)et->valueint : 604800) == 0) {
                        LOGW("netease login token saved");
                        cJSON *res = login_success_result(name, at->valuestring);
                        *terminal = true;
                        netease_music_login_pending_clear();
                        cJSON_Delete(root);

                        netease_play_tone(NETEASE_TONE_SUCCESS);
                        if (ui_message) *ui_message = NETEASE_SUCCESS_TEXT;
                        return res;
                    }
                    cJSON_Delete(root);

                    if (ui_message) *ui_message = NETEASE_ERROR_TEXT;
                    return login_error_result(name, NETEASE_ERROR_TEXT, "QR_POLL_FAILED");
                }
                cJSON_Delete(root);
            } else {
                ++failures;
                LOGW("netease login request failed: stage=%s rc=%d consecutive=%d",
                     sign_rc ? "sign" : "query", sign_rc ? sign_rc : query_rc, failures);
                if (sign_rc != -401 && sign_rc != -403 && query_rc != -401 && query_rc != -403 &&
                    (resume_pending || failures < 5)) {
                    login_poll_delay(deadline, started, lifetime);
                    continue;
                }

                netease_play_tone(NETEASE_TONE_ERROR);
                if (ui_message) *ui_message = NETEASE_ERROR_TEXT;
                return login_error_result(name, NETEASE_ERROR_TEXT, "QR_POLL_FAILED");
            }
            login_poll_delay(deadline, started, lifetime);
        }
        if (login_cancelled) {
            *terminal = login_discard_pending;
            if (ui_message) *ui_message = "已退出网易云扫码登录";
            return login_error_result(name, "已退出网易云扫码登录", "QR_EXPIRED");
        }
        /* Local QR lifetime elapsed: close UI silently while returning QR_EXPIRED
         * to any waiting MCP caller. An empty UI message means no result page or tone. */
        *terminal = true;
        if (ui_message) *ui_message = "";
        return login_error_result(name, "二维码已过期", "QR_EXPIRED");
    }
}

static cJSON *login_copy_args(cJSON *args, bool background, const char *call_id)
{
    cJSON *copy = cJSON_Duplicate(args, true);
    if (!copy) return NULL;
    cJSON_DeleteItemFromObject(copy, "resume_pending");
    cJSON_DeleteItemFromObject(copy, "mcp_call_id");
    if (!cJSON_AddBoolToObject(copy, "resume_pending", background)) goto failed;
    if (!background) {
        const cJSON *expire = mcp_tool_call_args_get(copy, "expire_seconds");
        uint64_t deadline = login_now_seconds() + login_lifetime_seconds(expire);
        char encoded_deadline[24];
        snprintf(encoded_deadline, sizeof(encoded_deadline), "%llu", (unsigned long long)deadline);
        cJSON_DeleteItemFromObject(copy, "login_deadline");
        if (!cJSON_AddStringToObject(copy, "login_deadline", encoded_deadline)) goto failed;
        if (call_id && call_id[0] &&
            !cJSON_AddStringToObject(copy, "mcp_call_id", call_id)) goto failed;
    }
    return copy;
failed:
    cJSON_Delete(copy);
    return NULL;
}

static int login_save_pending(cJSON *args)
{
    const cJSON *url = mcp_tool_call_args_get(args, "qrcode_url");
    const cJSON *key = mcp_tool_call_args_get(args, "uni_key");
    const cJSON *expire = mcp_tool_call_args_get(args, "login_deadline");
    uint64_t deadline = strtoull(expire->valuestring, NULL, 10);
    netease_music_login_pending_clear();
    return netease_music_login_pending_save(url->valuestring, key->valuestring, deadline);
}

/* The event bus queues replacements without waiting for network I/O. One
 * worker serializes both logins, so a late old response cannot touch new KV,
 * tokens or the new QR page. */
static void login_worker(void *arg)
{
    cJSON *args = arg;
    for (;;) {
        bool terminal = false;
        const char *ui_message = NETEASE_ERROR_TEXT;
        cJSON *result = login_run(NULL, NETEASE_LOGIN, args, &terminal, &ui_message);
        taskENTER_CRITICAL();
        cJSON *replacement = login_replacement;
        login_replacement = NULL;
        /* Close the admission window before cleanup. A request accepted
         * after this point must not be left without a worker to consume it. */
        login_background = false;
        if (replacement) {
            login_cancelled = false;
            login_discard_pending = false;
        }
        taskEXIT_CRITICAL();
        if (replacement) {
            cJSON_Delete(result);
            cJSON_Delete(args);
            args = replacement;
            LOGW("netease background login replaced by a new QR login");
            if (login_save_pending(args) == 0) continue;
            netease_play_tone(NETEASE_TONE_ERROR);
            ui_message = "网易云登录状态保存失败，请稍后再试";
            result = login_error_result(NETEASE_LOGIN, ui_message, "QR_POLL_FAILED");
            terminal = false;
        }
        /* Keep the record on retryable failures or wakeup; only an actual
         * terminal result discards it. Replaced workers publish no result. */
        if (terminal) netease_music_login_pending_clear();
        const cJSON *call_id_item = cJSON_GetObjectItemCaseSensitive(args, "mcp_call_id");
        const char *call_id = cJSON_IsString(call_id_item) && call_id_item->valuestring[0]
                              ? call_id_item->valuestring : NULL;
        if (call_id && !result) {
            result = login_error_result(NETEASE_LOGIN, NETEASE_ERROR_TEXT, "QR_POLL_FAILED");
        }
        const char *message = ui_message ? ui_message : NETEASE_ERROR_TEXT;
        voice_msg_pub(VOICE_MSG_CLOUD_NETEASE_LOGIN_RESULT, (void *)message, strlen(message) + 1);
        LOGW("netease login finished: error=%d",
             !result || cJSON_IsTrue(cJSON_GetObjectItem(result, "isError")));
        /* Clear busy before returning the async MCP result so an immediate
         * retry triggered by the response is not rejected as in-progress. */
        taskENTER_CRITICAL();
        login_busy = false;
        taskEXIT_CRITICAL();
        if (call_id && result) {
            (void)mcp_tool_call_result_response(call_id, result);
        }
        cJSON_Delete(result);
        cJSON_Delete(args);
        break;
    }
    vTaskDelete(NULL);
}

/* Return 1 when a worker was started, 0 when another login is active, and -1
 * when the worker could not be created. */
static int netease_login_start_worker(cJSON *args, const char *call_id, bool end_chat_session)
{
    taskENTER_CRITICAL();
    bool busy = login_busy;
    if (!busy) {
        login_busy = true;
        login_cancelled = false;
        login_discard_pending = false;
        login_background = !end_chat_session;
    }
    taskEXIT_CRITICAL();
    if (busy) return 0;
    netease_login_subscribe_events();
    cJSON *copy = login_copy_args(args, !end_chat_session, call_id);
    int error = -1;
    if (!copy) goto failed;
    if (end_chat_session) {
        /* Persist before the QR can be displayed. The phone may scan and
         * confirm while the device is off, without the device seeing 802. */
        if (login_save_pending(copy) != 0) {
            error = -2;
            goto failed;
        }
    }
    if (xTaskCreate(login_worker, "netease.login", 8192, copy, 3, NULL) != pdPASS) goto failed;
    if (end_chat_session) voice_msg_pub(VOICE_MSG_CLOUD_MCP_CHAT_EXIT, NULL, 0);
    voice_msg_pub(VOICE_MSG_CLOUD_NETEASE_LOGIN_ACTIVE, NULL, 0);
    return 1;
failed:
    cJSON_Delete(copy);
    taskENTER_CRITICAL();
    login_busy = false;
    taskEXIT_CRITICAL();
    return error;
}

/* Called after cloud authentication on every boot.  A pending record means a
 * QR was shown before power loss; rebuild the worker arguments and continue
 * polling with the original Haike uni_key. */
void netease_music_resume_pending_login(void)
{
    taskENTER_CRITICAL();
    bool busy = login_busy;
    taskEXIT_CRITICAL();
    if (busy) return;
    char url[NETEASE_LOGIN_URL_MAX], key[NETEASE_LOGIN_KEY_MAX];
    uint64_t deadline = 0;
    if (!netease_music_login_pending_get(url, sizeof(url), key, sizeof(key),
                                         &deadline)) return;
    if (deadline <= login_now_seconds()) {
        netease_music_login_pending_clear();
        return;
    }
    char encoded_deadline[24];
    snprintf(encoded_deadline, sizeof(encoded_deadline), "%llu", (unsigned long long)deadline);
    cJSON *args = cJSON_CreateObject();
    if (!args || !cJSON_AddStringToObject(args, "qrcode_url", url) ||
        !cJSON_AddStringToObject(args, "uni_key", key) ||
        !cJSON_AddStringToObject(args, "login_deadline", encoded_deadline)) {
        cJSON_Delete(args);
        return;
    }
    /* Allocation/task creation failures are retryable on the next cloud
     * authentication or boot; leave the original record intact. */
    (void)netease_login_start_worker(args, NULL, false);
    cJSON_Delete(args);
}

static cJSON *login_call(const char *id, const char *name, cJSON *args)
{
    if (!id || !id[0]) {
        return login_error_result(name, "网易云登录参数无效", "INVALID_PARAMS");
    }
    const cJSON *url = mcp_tool_call_args_get(args, "qrcode_url");
    const cJSON *key = mcp_tool_call_args_get(args, "uni_key");
    if (!cJSON_IsString(url) || !url->valuestring[0] || strlen(url->valuestring) >= 512 ||
        !cJSON_IsString(key) || !key->valuestring[0] ||
        strlen(key->valuestring) >= NETEASE_LOGIN_KEY_MAX)
        return login_error_result(name, "网易云登录参数无效", "INVALID_PARAMS");
    taskENTER_CRITICAL();
    bool busy = login_busy;
    bool replaceable = busy && login_background && !login_replacement;
    taskEXIT_CRITICAL();
    if (replaceable) {
        cJSON *replacement = login_copy_args(args, false, id);
        if (!replacement) return login_error_result(name, "无法启动网易云登录任务", "QR_POLL_FAILED");
        taskENTER_CRITICAL();
        bool accepted = login_busy && login_background && !login_replacement;
        if (accepted) {
            login_replacement = replacement;
            login_cancelled = true;
        }
        busy = login_busy;
        taskEXIT_CRITICAL();
        if (accepted) {
            /* End only the accepting session; the worker only takes over
             * polling and must never terminate a later conversation. */
            voice_msg_pub(VOICE_MSG_CLOUD_MCP_CHAT_EXIT, NULL, 0);
            return NULL;
        }
        cJSON_Delete(replacement);
    }
    if (busy) return login_error_result(name, "正在等待网易云扫码登录", "LOGIN_IN_PROGRESS");
    int started = netease_login_start_worker(args, id, true);
    if (started == 0) return login_error_result(name, "正在等待网易云扫码登录", "LOGIN_IN_PROGRESS");
    if (started < 0) {
        if (started == -2) return login_error_result(name, "网易云登录状态保存失败，请稍后再试", "QR_POLL_FAILED");
        return login_error_result(name, "无法启动网易云登录任务", "QR_POLL_FAILED");
    }
    return NULL;
}

static cJSON *play_list(const char *name)
{
    cJSON *tool = mcp_tool_list_info_create_default(name, "播放网易云音乐歌单");
    cJSON *items = cJSON_CreateObject();
    cJSON *props = cJSON_CreateObject();
    if (!tool || !items || !props) { cJSON_Delete(tool); cJSON_Delete(items); cJSON_Delete(props); return NULL; }
    cJSON_AddStringToObject(items, "type", "array");
    cJSON_AddItemToObject(items, "properties", props);
    cJSON_AddItemToObject(props, "itemid", cJSON_Parse("{\"type\":\"string\"}"));
    cJSON_AddItemToObject(props, "name", cJSON_Parse("{\"type\":\"string\"}"));
    cJSON_AddItemToObject(props, "playable", cJSON_Parse("{\"type\":\"boolean\"}"));
    cJSON_AddItemToObject(props, "url", cJSON_Parse("{\"type\":\"string\"}"));
    cJSON_AddItemToObject(props, "alg", cJSON_Parse("{\"type\":\"string\"}"));
    mcp_tool_info_add_json_property(tool, "result", items, true);
    return tool;
}

static cJSON *play_call(const char *id, const char *name, cJSON *args)
{
    (void)id;
    cJSON *result_obj = args ? cJSON_GetObjectItem(args, "result") : NULL;
    cJSON *array = cJSON_IsObject(result_obj) ? cJSON_GetObjectItem(result_obj, "items") : args;
    int count = cJSON_IsArray(array) ? cJSON_GetArraySize(array) : 0;
    if (count <= 0) return text_result(name, "暂无可播放音乐", true);
    int valid = 0;
    for (int i = 0; i < count; ++i) {
        cJSON *item = cJSON_GetArrayItem(array, i), *id_item = item ? cJSON_GetObjectItem(item, "itemid") : NULL;
        cJSON *playable = item ? cJSON_GetObjectItem(item, "playable") : NULL;
        if (cJSON_IsString(id_item) && id_item->valuestring[0] &&
            (!playable || !cJSON_IsFalse(playable))) valid++;
    }
    if (!valid) return text_result(name, "暂无可播放音乐", true);
    size_t size = sizeof(struct voice_msg_audio_items) + (size_t)valid * sizeof(struct voice_msg_audio_item);
    struct voice_msg_audio_items *items = lisa_mem_calloc(1, size);
    if (!items) return NULL;
    items->cnt = valid;
    int out = 0;
    for (int i = 0; i < count; ++i) {
        cJSON *item = cJSON_GetArrayItem(array, i), *id_item = item ? cJSON_GetObjectItem(item, "itemid") : NULL;
        cJSON *playable = item ? cJSON_GetObjectItem(item, "playable") : NULL;
        if (!cJSON_IsString(id_item) || !id_item->valuestring[0] ||
            (playable && cJSON_IsFalse(playable))) continue;
        cJSON *field = cJSON_GetObjectItem(item, "name");
        cJSON *url = cJSON_GetObjectItem(item, "url");
        cJSON *alg = cJSON_GetObjectItem(item, "alg");
        struct voice_msg_audio_item *dst = &items->items[out++];
        snprintf(dst->id, sizeof(dst->id), "%s", id_item->valuestring);
        if (cJSON_IsString(field)) snprintf(dst->name, sizeof(dst->name), "%s", field->valuestring);
        if (cJSON_IsNumber(playable)) dst->playable = playable->valueint != 0;
        if (cJSON_IsString(url)) snprintf(dst->url, sizeof(dst->url), "%s", url->valuestring);
        if (cJSON_IsString(alg)) snprintf(dst->alg, sizeof(dst->alg), "%s", alg->valuestring);
        dst->source = NETEASE_SOURCE;
    }
    voice_msg_pub(VOICE_MSG_CLOUD_MCP_CHAT_EXIT, NULL, 0);
    voice_msg_pub(VOICE_MSG_CLOUD_AUDIO_ITEM, items, size);
    lisa_mem_free(items);
    return text_result(name, "已提交网易云音乐播放请求", false);
}

MCP_TOOL_DEFINE(ls.built_in.login_netease_music, login_list, login_call);
MCP_TOOL_DEFINE(ls.built_in.play_netease_music, play_list, play_call);

