#include <stdio.h>
#include "mcp.h"
#include "miniapp.h"
#include "miniapp_synth.h"
#include "miniapp_audio.h"
#include "miniapp_storage.h"
#include "project_version.h"
#ifdef CONFIG_LISA_DISPLAY_DEVICE
#include "lisa_display.h"
#endif
#include "mcp_miniapp_result.h"
#include "service_camera.h"

static cJSON *capabilities_list(const char *name)
{
    cJSON *tool = cJSON_Parse("{\"description\":\"查询设备硬件能力及 Lua 小应用运行环境\","
                              "\"inputSchema\":{\"type\":\"object\",\"properties\":{},\"required\":[]}}");
    if (tool && !cJSON_AddStringToObject(tool, "name", name)) {
        cJSON_Delete(tool);
        return NULL;
    }
    return tool;
}

static cJSON *capabilities_call(const char *id, const char *name, cJSON *args)
{
    (void)id;
    if (args && (!cJSON_IsObject(args) || args->child)) {
        return miniapp_mcp_result(name, "expected empty arguments", true);
    }
    cJSON *root = cJSON_Parse("{\"schema_version\":2,\"firmware_info\":{\"type\":\"arcs-mini\"},"
                              "\"runtime\":{},\"hardware\":{\"display\":{},"
                              "\"input\":{\"buttons\":[]},\"audio\":{\"speaker\":true,\"microphone\":true},"
                              "\"lighting\":{\"leds\":[]}}}");
    if (!root) {
        return NULL;
    }
    cJSON *firmware = cJSON_GetObjectItemCaseSensitive(root, "firmware_info");
    cJSON *hardware = cJSON_GetObjectItemCaseSensitive(root, "hardware");
    cJSON *display = cJSON_GetObjectItemCaseSensitive(hardware, "display");
    cJSON *camera = cJSON_AddObjectToObject(hardware, "camera");
    cJSON *storage_hw = cJSON_AddObjectToObject(hardware, "storage");
    if (!cJSON_AddStringToObject(firmware, "version", PROJECT_VERSION_STR)) {
        goto failed;
    }
    if (!camera || !storage_hw || !cJSON_AddBoolToObject(camera, "supported", MINIAPP_HAS_CAMERA) ||
        !cJSON_AddBoolToObject(storage_hw, "tf_card", true) ||
        !cJSON_AddBoolToObject(hardware, "network", true)) {
        goto failed;
    }
#ifdef CONFIG_LISA_DISPLAY_DEVICE
    lisa_display_capabilities_t caps;
    lisa_device_t *dev = lisa_device_get("display");
    bool has_display = lisa_device_ready(dev) && lisa_display_get_capabilities(dev, &caps) == 0;
    if (!cJSON_AddBoolToObject(display, "supported", has_display)) {
        goto failed;
    }
    if (has_display && (!cJSON_AddNumberToObject(display, "width_px", caps.width) ||
                        !cJSON_AddNumberToObject(display, "height_px", caps.height))) {
        goto failed;
    }
#else
    if (!cJSON_AddBoolToObject(display, "supported", false)) {
        goto failed;
    }
#endif
    cJSON *buttons = cJSON_GetObjectItemCaseSensitive(
        cJSON_GetObjectItemCaseSensitive(hardware, "input"), "buttons");
    cJSON *button = cJSON_Parse("{\"id\":\"function\",\"label\":\"功能键\",\"events\":[\"click\"],"
                                 "\"position\":\"lower_left\",\"reserved_hold_ms\":3000}");
    if (!button || !cJSON_AddItemToArray(buttons, button)) {
        cJSON_Delete(button);
        goto failed;
    }
    cJSON *leds = cJSON_GetObjectItemCaseSensitive(
        cJSON_GetObjectItemCaseSensitive(hardware, "lighting"), "leds");
    cJSON *led = cJSON_Parse("{\"id\":\"status\",\"label\":\"状态灯\",\"color\":false}");
    if (!led || !cJSON_AddItemToArray(leds, led)) {
        cJSON_Delete(led);
        goto failed;
    }
#ifdef CONFIG_MINIAPP
    cJSON *runtime = cJSON_GetObjectItemCaseSensitive(root, "runtime");
    cJSON *sdk = cJSON_AddObjectToObject(runtime, "lua_sdk");
    if (!sdk || !cJSON_AddNumberToObject(sdk, "version", MINIAPP_API_VERSION) ||
        !cJSON_AddNumberToObject(sdk, "source_max_bytes", MINIAPP_SOURCE_MAX) ||
        !cJSON_AddNumberToObject(sdk, "heap_max_bytes", MINIAPP_LUA_HEAP_LIMIT)) {
        goto failed;
    }
#if MINIAPP_HAS_SCREEN
    cJSON *display_caps = cJSON_AddObjectToObject(sdk, "display");
    if (!display_caps || !cJSON_AddNumberToObject(display_caps, "status_bar_height_px", MINIAPP_STATUS_BAR_HEIGHT) ||
        !cJSON_AddNumberToObject(display_caps, "window_width_px", MINIAPP_SCREEN_WIDTH) ||
        !cJSON_AddNumberToObject(display_caps, "window_height_px", MINIAPP_SCREEN_HEIGHT - MINIAPP_STATUS_BAR_HEIGHT) ||
        !cJSON_AddBoolToObject(display_caps, "fullscreen", true)) goto failed;
    cJSON *screen = cJSON_AddObjectToObject(sdk, "screen");
    if (!screen || !cJSON_AddNumberToObject(screen, "width", MINIAPP_SCREEN_WIDTH) ||
        !cJSON_AddNumberToObject(screen, "height", MINIAPP_SCREEN_HEIGHT) ||
        !cJSON_AddNumberToObject(screen, "status_bar_height", MINIAPP_STATUS_BAR_HEIGHT) ||
        !cJSON_AddNumberToObject(screen, "window_width", MINIAPP_SCREEN_WIDTH) ||
        !cJSON_AddNumberToObject(screen, "window_height",
                                 MINIAPP_SCREEN_HEIGHT - MINIAPP_STATUS_BAR_HEIGHT)) goto failed;
    cJSON *graphics = cJSON_AddObjectToObject(sdk, "graphics");
    if (!graphics || !cJSON_AddNumberToObject(graphics, "max_shapes", MINIAPP_MAX_SHAPES) ||
        !cJSON_AddNumberToObject(graphics, "max_texts", MINIAPP_MAX_TEXTS) ||
        !cJSON_AddNumberToObject(graphics, "text_max_bytes", MINIAPP_TEXT_MAX)) goto failed;
#endif
    cJSON *http = cJSON_AddObjectToObject(sdk, "http");
    cJSON *tts = cJSON_AddObjectToObject(sdk, "tts");
    cJSON *audio = cJSON_AddObjectToObject(sdk, "audio");
    if (!http || !tts || !audio ||
        !cJSON_AddNumberToObject(audio, "max_url_bytes", MINIAPP_AUDIO_MAX_URL_BYTES) ||
        !cJSON_AddNumberToObject(audio, "max_players", 1) ||
        !cJSON_AddBoolToObject(audio, "live", true) ||
        !cJSON_AddBoolToObject(audio, "state_query", true)) goto failed;
#if MINIAPP_HAS_BUZZER
    cJSON *synth = cJSON_AddObjectToObject(sdk, "synth");
    if (!synth || !cJSON_AddNumberToObject(synth, "sample_rate", MINIAPP_SYNTH_RATE) ||
        !cJSON_AddNumberToObject(synth, "max_voices", MINIAPP_SYNTH_VOICES) ||
        !cJSON_AddNumberToObject(synth, "max_notes", MINIAPP_SYNTH_NOTES) ||
        !cJSON_AddNumberToObject(synth, "max_duration_ms", MINIAPP_SYNTH_MAX_DURATION_MS) ||
        !cJSON_AddNumberToObject(synth, "queue_depth", MINIAPP_SYNTH_QUEUE_DEPTH) ||
        !cJSON_AddBoolToObject(synth, "loop", true) ||
        !cJSON_AddBoolToObject(synth, "pause_resume", true)) goto failed;
    cJSON *waveforms = cJSON_Parse("[\"square\",\"triangle\",\"noise\"]");
    if (!waveforms || !cJSON_AddItemToObject(synth, "waveforms", waveforms)) {
        cJSON_Delete(waveforms);
        goto failed;
    }
#endif
    cJSON *methods = cJSON_Parse("[\"GET\",\"POST\"]");
    if (!methods || !cJSON_AddItemToObject(http, "methods", methods)) {
        cJSON_Delete(methods);
        goto failed;
    }
    if (!cJSON_AddNumberToObject(http, "max_pending", MINIAPP_HTTP_MAX_REQUESTS) ||
        !cJSON_AddBoolToObject(http, "body_ref", true) ||
        !cJSON_AddNumberToObject(http, "max_url_bytes", MINIAPP_HTTP_MAX_URL_BYTES) ||
        !cJSON_AddNumberToObject(http, "max_headers", MINIAPP_HTTP_MAX_HEADERS) ||
        !cJSON_AddNumberToObject(http, "max_headers_bytes", MINIAPP_HTTP_MAX_HEADER_BYTES) ||
        !cJSON_AddNumberToObject(http, "max_body_bytes", MINIAPP_HTTP_MAX_BODY_BYTES) ||
        !cJSON_AddNumberToObject(http, "max_response_bytes", MINIAPP_HTTP_MAX_RESPONSE_BYTES) ||
        !cJSON_AddNumberToObject(http, "default_response_bytes", MINIAPP_HTTP_DEFAULT_RESPONSE_BYTES) ||
        !cJSON_AddNumberToObject(http, "max_timeout_ms", MINIAPP_HTTP_MAX_TIMEOUT_MS) ||
        !cJSON_AddNumberToObject(http, "default_timeout_ms", MINIAPP_HTTP_DEFAULT_TIMEOUT_MS) ||
        !cJSON_AddBoolToObject(http, "stream_upload", true) ||
        !cJSON_AddNumberToObject(http, "max_blob_body_bytes", MINIAPP_HTTP_MAX_BODY_BYTES) ||
        !cJSON_AddNumberToObject(http, "max_stream_bytes", MINIAPP_HTTP_MAX_STREAM_BYTES) ||
        !cJSON_AddNumberToObject(http, "max_chunk_bytes", MINIAPP_HTTP_MAX_CHUNK_BYTES) ||
        !cJSON_AddNumberToObject(http, "max_queue_bytes", MINIAPP_HTTP_MAX_QUEUE_BYTES) ||
        !cJSON_AddNumberToObject(http, "upload_idle_timeout_ms", MINIAPP_HTTP_UPLOAD_IDLE_TIMEOUT_MS) ||
        !cJSON_AddNumberToObject(tts, "text_max_bytes", MINIAPP_TTS_TEXT_MAX) ||
        !cJSON_AddNumberToObject(tts, "max_pending", MINIAPP_TTS_MAX_PENDING) ||
        !cJSON_AddNumberToObject(tts, "timeout_ms", MINIAPP_TTS_TIMEOUT_MS)) {
        goto failed;
    }
    cJSON *asr = cJSON_AddObjectToObject(sdk, "asr");
    cJSON *vision = cJSON_AddObjectToObject(sdk, "vision");
    cJSON *imagegen = cJSON_AddObjectToObject(sdk, "imagegen");
    if (!asr || !vision || !imagegen ||
        !cJSON_AddNumberToObject(asr, "max_pending", 1) ||
        !cJSON_AddBoolToObject(asr, "interim_results", true) ||
        !cJSON_AddBoolToObject(asr, "vad", false) ||
        !cJSON_AddStringToObject(asr, "encoding", "pcm_s16le") ||
        !cJSON_AddNumberToObject(asr, "sample_rate", 16000) ||
        !cJSON_AddNumberToObject(asr, "channels", 1) ||
        !cJSON_AddNumberToObject(asr, "max_chunk_bytes", 4096) ||
        !cJSON_AddNumberToObject(asr, "max_queue_bytes", 16384) ||
        !cJSON_AddNumberToObject(asr, "timeout_ms", 60000) ||
        !cJSON_AddNumberToObject(asr, "idle_timeout_ms", 30000) ||
        !cJSON_AddNumberToObject(asr, "max_input_bytes", 1024 * 1024) ||
        !cJSON_AddNumberToObject(asr, "max_text_bytes", 2048) ||
        !cJSON_AddNumberToObject(vision, "max_pending", 1) ||
        !cJSON_AddNumberToObject(vision, "prompt_max_bytes", 512) ||
        !cJSON_AddNumberToObject(vision, "max_input_bytes", 512 * 1024) ||
        !cJSON_AddNumberToObject(vision, "max_text_bytes", 2048) ||
        !cJSON_AddNumberToObject(vision, "timeout_ms", 120000) ||
        !cJSON_AddNumberToObject(imagegen, "max_pending", 1) ||
        !cJSON_AddNumberToObject(imagegen, "prompt_max_bytes", 512) ||
        !cJSON_AddNumberToObject(imagegen, "max_url_bytes", MINIAPP_HTTP_MAX_URL_BYTES) ||
        !cJSON_AddNumberToObject(imagegen, "timeout_ms", 120000) ||
        !cJSON_AddNumberToObject(imagegen, "url_min_validity_ms", 60000) ||
        !cJSON_AddNumberToObject(sdk, "native_memory_max_bytes", MINIAPP_NATIVE_MEMORY_MAX_BYTES) ||
        !cJSON_AddNumberToObject(sdk, "cloud_max_pending", 2) ||
        !cJSON_AddStringToObject(sdk, "api6_contract_version", "6.0.0")) {
        goto failed;
    }
    cJSON *storage = cJSON_AddObjectToObject(sdk, "storage");
    if (!storage || !cJSON_AddNumberToObject(storage, "max_bytes", MINIAPP_STORAGE_MAX_BYTES) ||
        !cJSON_AddNumberToObject(storage, "max_apps", MINIAPP_STORAGE_MAX_APPS) ||
        !cJSON_AddNumberToObject(storage, "default_ttl_seconds", MINIAPP_STORAGE_DEFAULT_TTL) ||
        !cJSON_AddNumberToObject(storage, "max_ttl_seconds", MINIAPP_STORAGE_MAX_TTL) ||
        !cJSON_AddNumberToObject(storage, "write_interval_ms", MINIAPP_STORAGE_WRITE_INTERVAL_MS)) {
        goto failed;
    }
#if MINIAPP_HAS_CAMERA
    cJSON *blob = cJSON_AddObjectToObject(sdk, "blob");
    cJSON *camera_sdk = cJSON_AddObjectToObject(sdk, "camera");
    if (!blob || !camera_sdk ||
        !cJSON_AddNumberToObject(blob, "max_live", 1) ||
        !cJSON_AddNumberToObject(blob, "max_bytes", 512 * 1024) ||
        !cJSON_AddNumberToObject(blob, "max_consumers", 1) ||
        !cJSON_AddNumberToObject(camera_sdk, "max_pending", 1) ||
        !cJSON_AddNumberToObject(camera_sdk, "min_countdown_seconds", MINIAPP_CAMERA_MIN_COUNTDOWN) ||
        !cJSON_AddNumberToObject(camera_sdk, "max_countdown_seconds", MINIAPP_CAMERA_MAX_COUNTDOWN) ||
        !cJSON_AddNumberToObject(camera_sdk, "timeout_ms", MINIAPP_CAMERA_TIMEOUT_MS)) {
        goto failed;
    }
#endif
    cJSON *record = cJSON_AddObjectToObject(sdk, "record");
    if (!record || !cJSON_AddNumberToObject(record, "max_sessions", 1) ||
        !cJSON_AddStringToObject(record, "encoding", "pcm_s16le") ||
        !cJSON_AddNumberToObject(record, "sample_rate", 16000) ||
        !cJSON_AddNumberToObject(record, "channels", 1) ||
        !cJSON_AddBoolToObject(record, "noise_suppressed", true) ||
        !cJSON_AddNumberToObject(record, "default_chunk_ms", 10) ||
        !cJSON_AddNumberToObject(record, "max_duration_ms", 120000) ||
        !cJSON_AddNumberToObject(record, "max_event_queue_bytes", 32 * 640 * 2) ||
        !cJSON_AddItemToObject(record, "chunk_ms_values", cJSON_Parse("[10,20,40]"))) goto failed;
    cJSON *image = cJSON_AddObjectToObject(sdk, "image");
    if (!image || !cJSON_AddItemToObject(image, "formats", cJSON_Parse("[\"jpeg\"]")) ||
        !cJSON_AddItemToObject(image, "sources", cJSON_Parse("[\"http\",\"https\",\"storage\",\"blob\"]")) ||
        !cJSON_AddNumberToObject(image, "max_pending", 1) ||
        !cJSON_AddNumberToObject(image, "max_live", 1) ||
        !cJSON_AddNumberToObject(image, "max_per_frame", MINIAPP_MAX_IMAGES)) goto failed;
    cJSON_AddBoolToObject(image, "storage_source", true);
    cJSON_AddNumberToObject(image, "max_source_bytes", MINIAPP_IMAGE_MAX_SOURCE_BYTES);
    cJSON_AddNumberToObject(image, "max_source_pixels", MINIAPP_IMAGE_MAX_SOURCE_PIXELS);
    cJSON_AddNumberToObject(image, "max_url_bytes", MINIAPP_HTTP_MAX_URL_BYTES);
    cJSON_AddNumberToObject(image, "timeout_ms", 15000);
    cJSON_AddStringToObject(record, "format", "pcm_s16le");
    cJSON *fs = cJSON_AddObjectToObject(sdk, "fs");
    if (!fs || !cJSON_AddNumberToObject(fs, "max_pending", 4) ||
        !cJSON_AddNumberToObject(fs, "max_open_files", 4) ||
        !cJSON_AddNumberToObject(fs, "max_path_bytes", 256) ||
        !cJSON_AddNumberToObject(fs, "max_entries_per_page", 64) ||
        !cJSON_AddNumberToObject(fs, "default_entries_per_page", 64) ||
        !cJSON_AddNumberToObject(fs, "max_chunk_bytes", 4096) ||
        !cJSON_AddNumberToObject(fs, "max_queue_bytes", 16384) ||
        !cJSON_AddNumberToObject(fs, "max_file_bytes", 512 * 1024) ||
        !cJSON_AddNumberToObject(fs, "idle_timeout_ms", 30000) ||
        !cJSON_AddNumberToObject(fs, "operation_timeout_ms", 15000)) goto failed;
#endif
    char *text = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (!text) {
        return NULL;
    }
    cJSON *result = miniapp_mcp_result(name, text, false);
    cJSON_free(text);
    return result;
failed:
    cJSON_Delete(root);
    return miniapp_mcp_result(name, "device capabilities unavailable", true);
}

MCP_TOOL_DEFINE(ls.built_in.get_device_capabilities, capabilities_list, capabilities_call);
