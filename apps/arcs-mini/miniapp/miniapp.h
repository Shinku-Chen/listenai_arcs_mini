#ifndef ARCS_MINI_MINIAPP_H
#define ARCS_MINI_MINIAPP_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
typedef struct lua_State lua_State;

#define MINIAPP_API_VERSION 6
#define MINIAPP_LEGACY_API_VERSION 5
#define MINIAPP_STATUS_BAR_HEIGHT 36
#define MINIAPP_SCREEN_WIDTH CONFIG_MINIAPP_SCREEN_WIDTH
#define MINIAPP_SCREEN_HEIGHT CONFIG_MINIAPP_SCREEN_HEIGHT
#define MINIAPP_TEXT_FONT_PX 16
#define MINIAPP_SOURCE_MAX CONFIG_MINIAPP_SOURCE_MAX_BYTES
#define MINIAPP_MAX_SHAPES 256
#define MINIAPP_MAX_TEXTS 16
#define MINIAPP_MAX_IMAGES 4
#define MINIAPP_TEXT_MAX 63
#define MINIAPP_SYNTH_QUEUE_DEPTH 4
#define MINIAPP_SYNTH_MAX_DURATION_MS 60000
#define MINIAPP_LUA_HEAP_LIMIT CONFIG_MINIAPP_HEAP_MAX_BYTES
#define MINIAPP_TICK_MS 20u
#define MINIAPP_CHUNK_INSTRUCTION_LIMIT 500000u
#define MINIAPP_CHUNK_DEADLINE_MS 150u
#define MINIAPP_CALLBACK_INSTRUCTION_LIMIT 250000u
/* Allow occasional response parsing to exceed the tick interval. Runtime
 * statistics discount task preemption; the instruction limit stays bounded. */
#define MINIAPP_CALLBACK_DEADLINE_MS 500u
#define MINIAPP_BUTTON_EXIT_HOLD_MS 3000u
#define MINIAPP_BUZZER_MIN_HZ 100u
#define MINIAPP_BUZZER_MAX_HZ 5000u
#define MINIAPP_BUZZER_MIN_MS 20u
#define MINIAPP_BUZZER_MAX_MS 3000u
#define MINIAPP_TTS_TEXT_MAX 512u
#define MINIAPP_TTS_MAX_PENDING 1u
#define MINIAPP_TTS_TIMEOUT_MS 120000u
#define MINIAPP_AUDIO_STATE_MAX 16u
#define MINIAPP_HTTP_MAX_URL_BYTES 511u
#define MINIAPP_HTTP_MAX_REQUESTS 4u
#define MINIAPP_HTTP_DEFAULT_TIMEOUT_MS 10000u
#define MINIAPP_HTTP_MAX_TIMEOUT_MS 60000u
#define MINIAPP_HTTP_DEFAULT_RESPONSE_BYTES 8192u
#define MINIAPP_HTTP_MAX_RESPONSE_BYTES 32768u
#define MINIAPP_HTTP_MAX_HEADERS 16u
#define MINIAPP_HTTP_MAX_HEADER_BYTES 1024u
#define MINIAPP_HTTP_MAX_BODY_BYTES 8192u
#define MINIAPP_HTTP_MAX_STREAM_BYTES (512u * 1024u)
#define MINIAPP_HTTP_MAX_CHUNK_BYTES 4096u
#define MINIAPP_HTTP_MAX_QUEUE_BYTES 16384u
#define MINIAPP_HTTP_UPLOAD_IDLE_TIMEOUT_MS 30000u
#define MINIAPP_NATIVE_MEMORY_MAX_BYTES (2u * 1024u * 1024u)
#define MINIAPP_CAMERA_TIMEOUT_MS 30000u
#define MINIAPP_CAMERA_MIN_COUNTDOWN 3u
#define MINIAPP_CAMERA_MAX_COUNTDOWN 10u
/* Image sources are decoded on the same heap that backs the Lua VM. The board
 * decoder allocates one full YUV frame (1.5 bytes/pixel) on top of the RGB565
 * buffer (2 bytes/pixel), and a failed allocation panics the heap, so the size
 * is bounded and the remaining heap is checked before decoding. */
#define MINIAPP_IMAGE_MAX_SOURCE_BYTES (512u * 1024u)
#define MINIAPP_IMAGE_MAX_SOURCE_PIXELS (320u * 240u)
#ifdef CONFIG_MINIAPP_SCREEN
#define MINIAPP_HAS_SCREEN 1
#else
#define MINIAPP_HAS_SCREEN 0
#endif
#if MINIAPP_HAS_SCREEN && defined(CONFIG_LISA_CAMERA_DEVICE)
#define MINIAPP_HAS_CAMERA 1
#else
#define MINIAPP_HAS_CAMERA 0
#endif
#ifdef CONFIG_MINIAPP_BUTTON
#define MINIAPP_HAS_BUTTONS 1
#else
#define MINIAPP_HAS_BUTTONS 0
#endif
#ifdef CONFIG_MINIAPP_LED
#define MINIAPP_HAS_LEDS 1
#else
#define MINIAPP_HAS_LEDS 0
#endif
#ifdef CONFIG_MINIAPP_BUZZER
#define MINIAPP_HAS_BUZZER 1
#else
#define MINIAPP_HAS_BUZZER 0
#endif

typedef enum {
    MINIAPP_SHAPE_RECT,
    MINIAPP_SHAPE_CIRCLE,
    MINIAPP_SHAPE_LINE,
    MINIAPP_SHAPE_ARC,
} miniapp_shape_kind_t;

typedef struct {
    int16_t x;
    int16_t y;
    /* Rectangle size, line endpoint, or circle/arc radius in w. */
    int16_t w;
    int16_t h;
    uint32_t color;
    uint32_t border_color;
    uint16_t radius;
    uint16_t width;
    uint16_t start_angle;
    uint16_t end_angle;
    uint16_t order;
    uint8_t kind;
    uint8_t opacity;
    uint8_t fill;
    uint8_t rounded;
} miniapp_shape_t;

typedef struct {
    int16_t x;
    int16_t y;
    uint32_t color;
    uint16_t width;
    uint16_t order;
    uint8_t align;
    uint8_t opacity;
    char text[MINIAPP_TEXT_MAX + 1];
} miniapp_text_t;

typedef struct {
    uint32_t image_id;
    int16_t x;
    int16_t y;
    int16_t w;
    int16_t h;
    uint8_t fit;
    uint16_t order;
} miniapp_image_t;

typedef struct {
    uint32_t background;
    uint16_t shape_count;
    uint16_t text_count;
    uint16_t image_count;
    bool ordered;
    miniapp_shape_t shapes[MINIAPP_MAX_SHAPES];
    miniapp_text_t texts[MINIAPP_MAX_TEXTS];
    miniapp_image_t images[MINIAPP_MAX_IMAGES];
    bool fullscreen;
    bool presented;
} miniapp_scene_t;

/* Copy only live commands. Expanded budgets must not turn an empty frame
 * into a full-budget memory transfer on every Lua tick. */
static inline void miniapp_scene_copy(miniapp_scene_t *dst, const miniapp_scene_t *src)
{
    dst->background = src->background;
    dst->shape_count = src->shape_count;
    dst->text_count = src->text_count;
    dst->image_count = src->image_count;
    dst->ordered = src->ordered;
    memcpy(dst->shapes, src->shapes, src->shape_count * sizeof(src->shapes[0]));
    memcpy(dst->texts, src->texts, src->text_count * sizeof(src->texts[0]));
    memcpy(dst->images, src->images, src->image_count * sizeof(src->images[0]));
    dst->fullscreen = src->fullscreen;
    dst->presented = src->presented;
}

typedef struct {
    bool installed;
    bool active;
    uint32_t source_size;
    uint32_t source_hash;
    uint32_t frames;
    uint32_t dropped_frames;
    uint32_t last_frame_ms;
    uint32_t max_frame_ms;
    char last_error[128];
} miniapp_status_t;

/* Strings are bounded UTF-8 bytes; identifiers are opaque, never paths. */
#define MINIAPP_ID_MAX 127
#define MINIAPP_APP_DIR_MAX (MINIAPP_ID_MAX * 3 + 1)
#define MINIAPP_SANDBOX_PATH_MAX (sizeof("/SD:/miniapp/") + MINIAPP_APP_DIR_MAX + 256)
#define MINIAPP_VERSION_MAX 127
#define MINIAPP_NAME_MAX 127

typedef struct {
    char id[MINIAPP_ID_MAX + 1];
    char version[MINIAPP_VERSION_MAX + 1];
    char name[MINIAPP_NAME_MAX + 1];
    char hash[33];
    uint32_t size;
    uint8_t api_version; /* Resolved from source, retained in the Flash record. */
} miniapp_package_t;

/* Resolve the target from the first Lua line, or legacy target 5 when absent. */
int miniapp_source_resolve_api(const char *source, uint8_t *resolved_api, char *error,
                               size_t error_size);
bool miniapp_app_id_valid(const char *id);
bool miniapp_app_dir_name(const char *id, char *out, size_t out_size);

#ifdef CONFIG_MINIAPP
void miniapp_fs_register(lua_State *L);
void miniapp_fs_poll(lua_State *L, bool frozen);
void miniapp_fs_activate(lua_State *L);
void miniapp_fs_cancel_all(lua_State *owner);
const char *miniapp_vm_id(lua_State *L);
bool miniapp_vm_validating(lua_State *L);
void miniapp_register_function(lua_State *L, const char *table, const char *name, int (*function)(lua_State *));
int miniapp_init(void);
bool miniapp_is_active(void);
int miniapp_button_click(const char *button_id);
int miniapp_button_long_hold(const char *button_id);
int miniapp_exit(void);
/* Queue a local restore without blocking the button/event task. */
int miniapp_reopen(void);
/* One install at a time, including its download. Never queue a second install. */
bool miniapp_install_begin(void);
void miniapp_install_end(void);
bool miniapp_matches(const miniapp_package_t *package);
int miniapp_install(const miniapp_package_t *package, const char *source,
                    char *error, size_t error_size);
/* Synchronous RPC to the Lua task. Caller owns returned JSON (cJSON_Delete).
 * Never call from the Lua/UI tasks. NULL is reserved for allocation failure. */
struct cJSON;
struct cJSON *miniapp_describe(char *error, size_t error_size);
struct cJSON *miniapp_action(const char *action, const struct cJSON *arguments,
                            char *error, size_t error_size);
#else
static inline bool miniapp_is_active(void) { return false; }
#endif

int miniapp_ui_init(void);
int miniapp_ui_open(void);
int miniapp_ui_close(void);
int miniapp_ui_present(const miniapp_scene_t *scene);
void miniapp_ui_camera_present(uint32_t image_id, uint32_t countdown);
bool miniapp_ui_camera_restored(void);
bool miniapp_ui_image_in_use(uint32_t image_id);
bool miniapp_runtime_image_in_use(lua_State *L, uint32_t image_id);
bool miniapp_vm_io_allowed(lua_State *L);
void miniapp_runtime_callback_budget(lua_State *L);
int miniapp_ui_wait_frame(uint32_t timeout_ms);
void miniapp_ui_set_status_bar_enabled(bool enabled);
void miniapp_ui_set_status_bar_visible(bool visible);
bool miniapp_ui_status_bar_enabled(void);
void miniapp_runtime_ui_closed(void);
int miniapp_runtime_set_fullscreen(lua_State *L, bool enabled);

#endif
