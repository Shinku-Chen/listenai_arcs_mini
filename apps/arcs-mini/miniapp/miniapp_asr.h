#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct miniapp_asr miniapp_asr_t;

typedef enum {
    MINIAPP_ASR_STARTED = 1,
    MINIAPP_ASR_TEXT,
    MINIAPP_ASR_FINISHED,
    MINIAPP_ASR_ERROR,
} miniapp_asr_event_t;

typedef void (*miniapp_asr_event_cb_t)(miniapp_asr_t *asr,
                                       miniapp_asr_event_t event,
                                       const char *text,
                                       bool final,
                                       const char *error,
                                       void *user);

miniapp_asr_t *miniapp_asr_create(bool interim, bool vad,
                                  miniapp_asr_event_cb_t cb, void *user);
int miniapp_asr_start(miniapp_asr_t *asr);
int miniapp_asr_write(miniapp_asr_t *asr, const uint8_t *data, uint32_t size);
int miniapp_asr_finish(miniapp_asr_t *asr);
int miniapp_asr_cancel(miniapp_asr_t *asr);
bool miniapp_asr_expired(miniapp_asr_t *asr);
void miniapp_asr_destroy(miniapp_asr_t *asr);
