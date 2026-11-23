#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "cJSON.h"
#include "lisa_log.h"
#include "mcp.h"
#include "app_datas.h"
#include "kv_user.h"
#include "lisa_kv.h"
#include "voice_cloud.h"

#include "apps/llm/models/model_voice.h"
#include "voice_msg.h"


#define TAG "mcp_tool_duplex"

static const char *interaction_mode_desc(app_interaction_mode_t mode)
{
    switch (mode) {
    case APP_INTERACTION_MODE_FULL_DUPLEX:
        return "全双工可打断模式";
    case APP_INTERACTION_MODE_MULTI_NO_INTERRUPT:
        return "全双工不可打断模式";
    case APP_INTERACTION_MODE_SINGLE:
        return "单工模式";
    default:
        return "未知模式";
    }
}

static bool interaction_mode_parse(cJSON *args, app_interaction_mode_t *mode)
{
    const cJSON *mode_json = mcp_tool_call_args_get(args, "mode");
    if (mode_json && cJSON_IsString(mode_json) && mode_json->valuestring) {
        const char *mode_str = mode_json->valuestring;
        if (!strcmp(mode_str, "single")) {
            *mode = APP_INTERACTION_MODE_SINGLE;
            return true;
        }
        if (!strcmp(mode_str, "duplex")) {
            *mode = APP_INTERACTION_MODE_FULL_DUPLEX;
            return true;
        }
        if (!strcmp(mode_str, "duplex_no_interrupt")) {
            *mode = APP_INTERACTION_MODE_MULTI_NO_INTERRUPT;
            return true;
        }
    }

    return false;
}

static cJSON *duplex_switch_list(const char *name)
{
    cJSON *tool = mcp_tool_list_info_create_default(name,
        "该工具用于切换交互模式：全双工可打断、全双工不可打断、单工模式");
    if (!tool) {
        return NULL;
    }

    cJSON *mode_property = cJSON_CreateObject();
    cJSON *mode_enum = cJSON_CreateArray();
    if (!mode_property || !mode_enum) {
        cJSON_Delete(mode_property);
        cJSON_Delete(mode_enum);
        cJSON_Delete(tool);
        return NULL;
    }

    cJSON_AddStringToObject(mode_property, "type", "string");
    cJSON_AddStringToObject(mode_property, "description", "Interaction mode value.");
    cJSON_AddItemToArray(mode_enum, cJSON_CreateString("single"));
    cJSON_AddItemToArray(mode_enum, cJSON_CreateString("duplex"));
    cJSON_AddItemToArray(mode_enum, cJSON_CreateString("duplex_no_interrupt"));
    cJSON_AddItemToObject(mode_property, "enum", mode_enum);
    mcp_tool_info_add_json_property(tool, "mode", mode_property, true);

    return tool;
}

static cJSON *duplex_switch_result(const char *name, const char *message, bool error)
{
    cJSON *result = mcp_tool_call_result_create(name);
    cJSON *content = result ? cJSON_AddArrayToObject(result, "content") : NULL;
    cJSON *item = cJSON_CreateObject();
    if (!result || !content || !item) {
        cJSON_Delete(item);
        cJSON_Delete(result);
        return NULL;
    }
    if (!cJSON_AddItemToArray(content, item)) {
        cJSON_Delete(item);
        cJSON_Delete(result);
        return NULL;
    }
    if (!cJSON_AddStringToObject(item, "type", "text") ||
        !cJSON_AddStringToObject(item, "text", message) ||
        !cJSON_AddBoolToObject(result, "isError", error)) {
        cJSON_Delete(result);
        return NULL;
    }
    return result;
}

static bool duplex_mode_is_current(app_interaction_mode_t mode)
{
    const struct app_datas *data = get_app_datas();
    model_voice_wakeup_mode_t wakeup_mode = app_interaction_mode_is_continuous(mode) ?
        MODEL_VOICE_WAKEUP_MODE_VOICE_MULTI : MODEL_VOICE_WAKEUP_MODE_VOICE_SINGLE;
    return data && data->int_mode == mode && app_interaction_mode_get_effective(data) == mode &&
        (data->voice_work_mode & (VOICE_WORK_MODE_BUTTON_WAKEUP | VOICE_WORK_MODE_VOICE_WAKEUP)) ==
            VOICE_WORK_MODE_VOICE_WAKEUP &&
        model_voice_wakeup_mode_get() == wakeup_mode;
}

static cJSON *duplex_switch_call(const char *id, const char *name, cJSON *args)
{
    (void)id;
    app_interaction_mode_t interaction_mode = APP_INTERACTION_MODE_SINGLE;
    if (!interaction_mode_parse(args, &interaction_mode)) {
        LOGE("mode parameter not found or invalid");
        return duplex_switch_result(name, "mode must be single, duplex or duplex_no_interrupt", true);
    }

    /* Connection initialization can resend the active mode after capture has
     * started. Do not cancel that conversation for an idempotent request. */
    if (duplex_mode_is_current(interaction_mode)) {
        LOGI("interaction mode already active -> %d", interaction_mode);
        char text[96];
        snprintf(text, sizeof(text), "当前已是%s", interaction_mode_desc(interaction_mode));
        return duplex_switch_result(name, text, false);
    }

    LOGI("switch interaction mode -> %d", interaction_mode);

    if (model_voice_interaction_mode_set((int)interaction_mode) != 0) {
        LOGE("model_voice_interaction_mode_set failed");
        /* NULL denotes a pending asynchronous call. No callback is scheduled
         * on this synchronous failure, so report it to the caller now. */
        return duplex_switch_result(name, "Interaction mode is unavailable; current mode was preserved", true);
    }

    voice_msg_pub(VOICE_MSG_CLOUD_MCP_CHAT_EXIT, NULL, 0);
    char text[96];
    snprintf(text, sizeof(text), "已切换到%s", interaction_mode_desc(interaction_mode));
    return duplex_switch_result(name, text, false);
}

MCP_TOOL_DEFINE(ls.built_in.switch_full_duplex_v2, duplex_switch_list, duplex_switch_call);
