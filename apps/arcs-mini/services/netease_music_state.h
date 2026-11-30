#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define NETEASE_ACCESS_TOKEN_MAX 512
#define NETEASE_REFRESH_TOKEN_MAX 512
#define NETEASE_LOGIN_URL_MAX 512
#define NETEASE_LOGIN_KEY_MAX 256

int netease_music_token_save(const char *access_token, const char *refresh_token,
                             uint32_t expire_seconds);
int netease_music_token_clear(void);
bool netease_music_token_get(char *access_token, size_t access_size,
                             char *refresh_token, size_t refresh_size,
                             uint32_t *expire_seconds);
const char *netease_music_access_token(void);

/* Start periodic background refresh after cloud authentication. */
int netease_music_token_maintenance_start(void);

/* Persist an in-progress QR login so a power loss does not discard the
 * polling key. The absolute deadline is written once and survives reboots. */
int netease_music_login_pending_save(const char *qrcode_url, const char *uni_key,
                                    uint64_t deadline);
void netease_music_login_pending_clear(void);
bool netease_music_login_pending_get(char *qrcode_url, size_t url_size,
                                     char *uni_key, size_t key_size,
                                     uint64_t *deadline);

/* Execute a signed Haike request and refresh the local token once when the
 * response reports an expired/invalid access token. */
int netease_music_get_json(const char *opi_cmd, const char *biz_content,
                           char *json, size_t json_size);

