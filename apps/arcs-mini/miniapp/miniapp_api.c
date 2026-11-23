#include "miniapp.h"

#include <stdio.h>
#include <string.h>

bool miniapp_app_id_valid(const char *id)
{
    size_t length = 0;
    if (!id) return false;
    while (length <= MINIAPP_ID_MAX && id[length]) ++length;
    if (!length || length > MINIAPP_ID_MAX) return false;
    for (size_t i = 0; i < length; ++i) {
        const unsigned char *p = (const unsigned char *)id + i;
        if (*p < 0x20 || *p == '/' || *p == '\\') {
            return false;
        }
    }
    return true;
}

bool miniapp_app_dir_name(const char *id, char *out, size_t out_size)
{
    static const char hex[] = "0123456789abcdef";
    size_t used = 0;
    if (!miniapp_app_id_valid(id) || !out || !out_size) return false;
    for (const unsigned char *p = (const unsigned char *)id; *p; ++p) {
        bool plain = ('a' <= *p && *p <= 'z') || ('A' <= *p && *p <= 'Z') ||
                     ('0' <= *p && *p <= '9') || *p == '_' || *p == '-';
        size_t add = plain ? 1 : 3;
        if (used + add + 1 > out_size) return false;
        if (plain) out[used++] = (char)*p;
        else {
            out[used++] = '~';
            out[used++] = hex[*p >> 4];
            out[used++] = hex[*p & 0xf];
        }
    }
    out[used] = '\0';
    return true;
}

/* API 6 contract: the first Lua line may declare the target version only as
 * `-- @lua_api N` (N is 2..6, with no leading zero or trailing text). Older
 * scripts without a declaration use the legacy target 5. */
static int miniapp_source_target_api(const char *source)
{
    if (!source) return -1;

    const char *line_end = strchr(source, '\n');
    size_t len = line_end ? (size_t)(line_end - source) : strlen(source);
    if (len && source[len - 1] == '\r') --len;

    const char *p = source;
    const char *end = source + len;
    while (p < end && (*p == ' ' || *p == '\t')) ++p;
    if (end - p < 2 || p[0] != '-' || p[1] != '-') return 0;
    p += 2;
    while (p < end && (*p == ' ' || *p == '\t')) ++p;

    static const char tag[] = "@lua_api";
    const size_t tag_len = sizeof(tag) - 1;
    if ((size_t)(end - p) < tag_len || strncmp(p, tag, tag_len) != 0) {
        return 0;
    }
    p += tag_len;
    if (p < end && ((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') ||
                    (*p >= '0' && *p <= '9') || *p == '_')) {
        return 0;
    }
    if (p >= end || *p != ' ') return -1;
    ++p;
    if (p >= end || *p < '0' || *p > '9') return -1;
    int value = 0;
    int digits = 0;
    while (p < end && *p >= '0' && *p <= '9') {
        value = value * 10 + (*p - '0');
        ++digits;
        ++p;
    }
    if (p != end || digits != 1 || value < 2 || value > MINIAPP_API_VERSION) return -1;
    return value;
}

int miniapp_source_resolve_api(const char *source, uint8_t *resolved_api, char *error,
                               size_t error_size)
{
    int declared_api = miniapp_source_target_api(source);
    if (declared_api < 0) {
        if (error && error_size) {
            snprintf(error, error_size, "invalid @lua_api declaration; use -- @lua_api 6");
        }
        return -1;
    }
    if (!declared_api) declared_api = MINIAPP_LEGACY_API_VERSION;
    if (resolved_api) *resolved_api = (uint8_t)declared_api;
    return 0;
}
