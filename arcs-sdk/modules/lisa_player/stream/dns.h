#ifndef __DNS_H__
#define __DNS_H__

#if (ONLY_OFFLINE == 0)

#include <stdlib.h>
#if defined(CSK6_PLATFORM)
#include "sockets.h"
#elif defined(ARCS_PLATFORM)
#include "lwip/sockets.h"
#else
#include <sys/socket.h>
#endif

typedef enum DNS_RESOLVE_FROM {
    DNS_RESOLVE_F_NONE = 0,
    DNS_RESOLVE_F_NETWORK = 1,
    DNS_RESOLVE_F_CACHE = 2,
} DNS_RESOLVE_FROM;

/**
 * DNS解析
 * @param   host    域名
 * @param   ip      解析出的IP信息
 * @param   from    0: 网络获取, 1: 从缓存获取
 * @return  0   解析成功
 * @return  -1  解析失败
 */
int dns_resolve(const char *host, struct sockaddr *ip, DNS_RESOLVE_FROM *from);

/**
 * 删除指定的DNS缓存
 * @param   host    域名
 */
void delete_ip(const char *host);

/**
 * 清空全部 DNS 缓存，默认网卡切换后调用
 */
void dns_clear_cache(void);

/**
 * 打印DNS缓存信息
 */
void dns_show_cache();

#endif /* ONLY_OFFLINE == 0 */
#endif // __DNS_H__
