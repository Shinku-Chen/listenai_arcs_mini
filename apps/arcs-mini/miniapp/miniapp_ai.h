#ifndef MINIAPP_AI_H
#define MINIAPP_AI_H

#include "lua.h"
#include "lvgl.h"
#include <stdbool.h>
#include <stdint.h>

void miniapp_ai_register(lua_State *L);
void miniapp_ai_set_app_id(const char *id);
void miniapp_ai_poll(lua_State *L, bool frozen);
void miniapp_ai_cancel_all(lua_State *owner);
bool miniapp_ai_camera_active(void);
bool miniapp_ai_camera_button(lua_State *owner, bool long_hold);
const lv_img_dsc_t *miniapp_ai_image_get(uint32_t image_id);
bool miniapp_ai_image_is_dynamic(uint32_t image_id);
bool miniapp_ai_image_valid(lua_State *L, uint32_t image_id);
void miniapp_ai_image_lock(void);
void miniapp_ai_image_unlock(void);
const uint8_t *miniapp_ai_blob_data(uint32_t blob_id, uint32_t *size);
bool miniapp_ai_blob_consumer_acquire(uint32_t blob_id);
void miniapp_ai_blob_consumer_release(uint32_t blob_id);
bool miniapp_ai_storage_path_busy(lua_State *owner, const char *relative);
/* 16 kHz mono PCM already processed by the shared speech front end. */
void miniapp_ai_audio_feed_mono(const int16_t *pcm, uint32_t samples);
/* True while Lua recording is active or its final queued chunks are draining. */
bool miniapp_ai_recording_active(void);
#endif
