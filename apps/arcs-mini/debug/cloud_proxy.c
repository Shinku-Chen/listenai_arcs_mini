/* Application-only diagnostic routing; the SDK and playback path stay intact. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "lsc.h"
#include "lisa_kv.h"

#define TAG "cloud_proxy"
#include "lisa_log.h"

int __real_lsc_init(lsc_config_t *config);

/* Accept an explicit IPv4/DNS host:port. No URL path, credentials or IPv6. */
static int proxy_parse_address(const char *address, char *host, size_t host_size,
                               char port[6])
{
    const char *colon = address ? strchr(address, ':') : NULL;
    if (!colon || colon == address || (size_t)(colon - address) >= host_size) {
        return -1;
    }
    for (const char *p = address; p < colon; ++p) {
        if (!((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') ||
              (*p >= '0' && *p <= '9') || *p == '.' || *p == '-')) {
            return -1;
        }
    }
    size_t port_len = strlen(colon + 1);
    if (port_len == 0 || port_len > 5) {
        return -1;
    }
    for (const char *p = colon + 1; *p; ++p) {
        if (*p < '0' || *p > '9') {
            return -1;
        }
    }
    unsigned long number = strtoul(colon + 1, NULL, 10);
    if (number == 0 || number > 65535) {
        return -1;
    }
    memcpy(host, address, (size_t)(colon - address));
    host[colon - address] = '\0';
    snprintf(port, 6, "%lu", number);
    return 0;
}

int __wrap_lsc_init(lsc_config_t *config)
{
    char *address = NULL;
    char host[128];
    char port[6];
    char token_url[192];

    if (!config) {
        return __real_lsc_init(config);
    }
    int kv_ret = lisa_kv_get_string("user.cloud_proxy", &address);
    if (kv_ret != 0 || !address || !address[0]) {
        if (address) lisa_kv_free(address);
        return __real_lsc_init(config);
    }
    int ret = proxy_parse_address(address, host, sizeof(host), port);
    lisa_kv_free(address);
    if (ret != 0) {
        LOGE("Invalid user.cloud_proxy; expected computer IPv4/hostname:port");
        return -1;
    }

    snprintf(token_url, sizeof(token_url), "http://%s:%s/v1/auth/tokens", host, port);
    lsc_config_t routed = *config;
    lsc_server_config_t server = {0};
    if (config->server_config) server = *config->server_config;
    server.host = host;
    server.host_staging = host;
    server.host_integration = host;
    server.port = port;
    server.scheme = "ws";
    server.token_url = token_url;
    server.token_url_staging = token_url;
    server.token_url_integration = token_url;
    routed.server_config = &server;

    LOGW("Cloud debug proxy active: %s:%s (mode=%d)", host, port, config->device_mode);
    /* lsc_init deep-copies the server strings before returning. */
    return __real_lsc_init(&routed);
}
