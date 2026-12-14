#define _POSIX_C_SOURCE 200809L

#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define ONLY_OFFLINE 0
#define LINUX_PLATFORM 1
#define CONFIG_SDK_MODULE_LISA_PLAYER_STATIC_DNS_CACHE 1

#define __LISA_MEM__
#define __LISA_OS_TIME__
#define __LISA_OS_MUTEX__
#define __LISA_COMMON_TYPEDEF__
#define __LISA_PLAYER_LOG_H__
#define __SYSUTILS_H__
#define __psram_bss__
#define LISA_OS_WAIT_FOREVER 0xffffffffU
static void test_log(const char *tag, const char *format, ...)
{
    (void)tag;
    (void)format;
}
#define LISA_PLY_LOGD(...) test_log(__VA_ARGS__)
#define LISA_PLY_LOGE(...) test_log(__VA_ARGS__)
#define LISA_PLY_LOGI(...) test_log(__VA_ARGS__)

typedef struct { int unused; } lisa_mutex_t;
static lisa_mutex_t s_test_mutex;
static uint64_t s_now;

static lisa_mutex_t *lisa_mutex_create(void) { return &s_test_mutex; }
static int lisa_mutex_lock(lisa_mutex_t *mutex, int timeout)
{
    (void)mutex;
    (void)timeout;
    return 0;
}
static int lisa_mutex_unlock(lisa_mutex_t *mutex)
{
    (void)mutex;
    return 0;
}
static uint64_t lisa_os_get_tick_ms(void) { return s_now; }
void *lisa_mem_alloc(uint32_t size)
{
    (void)size;
    assert(!"static DNS cache allocated a node");
    return NULL;
}
void lisa_mem_free(void *ptr)
{
    (void)ptr;
    assert(!"static DNS cache freed a node");
}

#include "../../stream/dns.c"

static int cache_count(void)
{
    int count = 0;
    for (dns_info *pos = s_dns_head; pos; pos = pos->next) ++count;
    return count;
}

int main(void)
{
    struct sockaddr addr = {0};
    struct sockaddr out = {0};
    char host[32];
    char long_host[257];
    DNS_RESOLVE_FROM from;

    assert(dns_module_init());
    for (int i = 0; i < DNS_STATIC_CACHE_COUNT; ++i) {
        snprintf(host, sizeof(host), "host-%d", i);
        addr.sa_data[0] = (char)i;
        s_now++;
        _add_host(host, &addr);
    }
    assert(cache_count() == DNS_STATIC_CACHE_COUNT);
    assert(_qry_host("host-0", &out));
    s_now++;
    _add_host("host-16", &addr);
    assert(cache_count() == DNS_STATIC_CACHE_COUNT);
    assert(!_qry_host("host-1", &out));
    assert(_qry_host("host-0", &out));

    addr.sa_data[0] = 42;
    s_now++;
    _add_host("host-0", &addr);
    assert(cache_count() == DNS_STATIC_CACHE_COUNT);
    assert(_qry_host("host-0", &out) && out.sa_data[0] == 42);

    memset(long_host, 'a', sizeof(long_host) - 1);
    long_host[sizeof(long_host) - 1] = '\0';
    _add_host(long_host, &addr);
    assert(cache_count() == DNS_STATIC_CACHE_COUNT);

    delete_ip("host-0");
    assert(!_qry_host("host-0", &out));
    assert(cache_count() == DNS_STATIC_CACHE_COUNT - 1);
    s_now += DNS_REFRESH_TIMEOUT;
    assert(!_qry_host("host-16", &out));
    dns_clear_cache();
    assert(cache_count() == 0);

    assert(dns_resolve("127.0.0.1", &out, &from) == 0);
    assert(from == DNS_RESOLVE_F_NETWORK);
    assert(dns_resolve("127.0.0.1", &out, &from) == 0);
    assert(from == DNS_RESOLVE_F_CACHE);
    puts("static DNS cache tests passed");
    return 0;
}
