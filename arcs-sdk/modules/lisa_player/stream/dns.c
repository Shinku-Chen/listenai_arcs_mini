/*
 * Copyright (c) 2022-2026, LISTENAI
 * SPDX-License-Identifier: Apache-2.0
 */

#if (ONLY_OFFLINE == 0)

#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include "dns.h"
#include "lisa_mem.h"
#include "lisa_time.h"
#include "lisa_mutex.h"
#include "player_log.h"
#include "lisa_typedef.h"
#if CONFIG_SDK_MODULE_LISA_PLAYER_STATIC_DNS_CACHE
#include "sysutils.h"
#define DNS_STATIC_CACHE_COUNT 16
#define DNS_STATIC_HOST_CAP 256
#endif
#if defined(ARCS_PLATFORM)
#include "lwip/netdb.h"
#else
#include "netdb.h"
#endif
#if defined(CSK6_PLATFORM)
#include "inet.h"
#include "sockets.h"
#elif defined(ARCS_PLATFORM)
#include "lwip/inet.h"
#include "lwip/sockets.h"
#elif defined(R528_PLATFORM) || defined(R328_PLATFORM) || defined(RK3506_PLATFORM) || defined(LINUX_PLATFORM)
#include "arpa/inet.h"
#include "netinet/in.h"
#include <sys/socket.h>
#else
#error add include file for dns
#endif

#define TAG "dns"

#define IP_MAX_LEN (16)

/**
 * DNS缓存超时时间是否使用变量形式
 * @note	正式项目关闭此宏
 */
#define DNS_TIMEOUT_USE_VAR (0)
/**
 * 调试外部修改IP字节序
 * @note	正式项目关闭此宏
 */
#define DNS_DEBUG_EDIT_IPADDR (0)

static bool s_dns_inited = false;
static lisa_mutex_t *s_mutex = NULL;

#if DNS_TIMEOUT_USE_VAR
static uint32_t DNS_REFRESH_TIMEOUT = 12 * 60 * 60 * 1000;
#else
#define DNS_REFRESH_TIMEOUT (12 * 60 * 60 * 1000)
#endif

typedef struct dns_info_s
{
	struct dns_info_s *next;
	// 域名
	char *host;
	// IP结构体信息
	struct sockaddr addr;
	// 最后更新的时间
	uint64_t last_time;
#if CONFIG_SDK_MODULE_LISA_PLAYER_STATIC_DNS_CACHE
	uint64_t last_used;
	char host_storage[DNS_STATIC_HOST_CAP];
#endif
} dns_info;

static dns_info *s_dns_head = NULL;
#if CONFIG_SDK_MODULE_LISA_PLAYER_STATIC_DNS_CACHE
static dns_info s_dns_slots[DNS_STATIC_CACHE_COUNT] __psram_bss__;
#endif

static void _release_info(dns_info *info)
{
#if CONFIG_SDK_MODULE_LISA_PLAYER_STATIC_DNS_CACHE
	info->host = NULL;
	info->next = NULL;
#else
	lisa_mem_free(info->host);
	lisa_mem_free(info);
#endif
}

#if CONFIG_SDK_MODULE_LISA_PLAYER_STATIC_DNS_CACHE
/* Called with s_mutex held. An expired entry wins over an LRU eviction. */
static dns_info *_acquire_slot(uint64_t now)
{
	for (size_t i = 0; i < DNS_STATIC_CACHE_COUNT; ++i)
	{
		if (s_dns_slots[i].host == NULL) return &s_dns_slots[i];
	}
	dns_info *victim = NULL;
	for (dns_info *pos = s_dns_head; pos; pos = pos->next)
	{
		if ((now - pos->last_time) >= (uint64_t)DNS_REFRESH_TIMEOUT)
		{
			victim = pos;
			break;
		}
		if (victim == NULL || pos->last_used < victim->last_used) victim = pos;
	}
	if (victim == NULL) return NULL;
	dns_info **link = &s_dns_head;
	while (*link != victim) link = &(*link)->next;
	*link = victim->next;
	_release_info(victim);
	return victim;
}
#endif

/**
 * 从缓存中查找指定Host对应的IP结构体信息
 * @param	host	域名
 * @param	addr	查询结果
 * @return  true		查到
 * @return  false	未查到
 */
static bool _qry_host(const char *host, struct sockaddr *addr)
{
	if (!host || !addr) return false;

	dns_info **link = &s_dns_head;
	uint64_t cur_time = lisa_os_get_tick_ms();

	while (*link)
	{
		dns_info *pos = *link;
		// 找到相同的Host
		if (strcmp(pos->host, host) == 0)
		{
			// DNS缓存超时了
			if ((cur_time - pos->last_time) >= (uint64_t)DNS_REFRESH_TIMEOUT)
			{
				struct sockaddr_in *cached_addr = (struct sockaddr_in *)(&pos->addr);
				LISA_PLY_LOGD(TAG, "dns timeout, host: %s ip: %u", pos->host, cached_addr->sin_addr);
				*link = pos->next;
				_release_info(pos);
			}
			else
			{
				memcpy(addr, &pos->addr, sizeof(struct sockaddr));
#if CONFIG_SDK_MODULE_LISA_PLAYER_STATIC_DNS_CACHE
				pos->last_used = cur_time;
#endif
				return true;
			}
			break;
		}
		link = &pos->next;
	}
	return false;
}

static void _add_host(const char *host, const struct sockaddr *addr)
{
#if CONFIG_SDK_MODULE_LISA_PLAYER_STATIC_DNS_CACHE
	size_t len = strlen(host);
	if (len >= DNS_STATIC_HOST_CAP) return;
	uint64_t now = lisa_os_get_tick_ms();
	for (dns_info *pos = s_dns_head; pos; pos = pos->next)
	{
		if (strcmp(pos->host, host) == 0)
		{
			memcpy(&pos->addr, addr, sizeof(struct sockaddr));
			pos->last_time = now;
			pos->last_used = now;
			return;
		}
	}
	dns_info *info = _acquire_slot(now);
	if (info == NULL) return;
	memcpy(info->host_storage, host, len + 1);
	info->host = info->host_storage;
	memcpy(&info->addr, addr, sizeof(struct sockaddr));
	info->last_time = now;
	info->last_used = now;
	info->next = NULL;
	dns_info **tail = &s_dns_head;
	while (*tail) tail = &(*tail)->next;
	*tail = info;
#else
	dns_info *info = lisa_mem_alloc(sizeof(dns_info));
	if (info)
	{
		info->host = lisa_mem_alloc(strlen(host) + 1);
		// 备份Host
		if (info->host)
		{
			strcpy(info->host, host);
		}
		else
		{
			LISA_PLY_LOGE(TAG, "malloc host fail");
			lisa_mem_free(info);
			return;
		}
		// 备份IP结构体
		memcpy(&info->addr, addr, sizeof(struct sockaddr));
		// 计算最后时间
		info->last_time = lisa_os_get_tick_ms();
		info->next = NULL;
		// 添加到链表
		dns_info **tail = &s_dns_head;
		while (*tail)
		{
			tail = &(*tail)->next;
		}
		*tail = info;
	}
	else
	{
		LISA_PLY_LOGE(TAG, "malloc dns info fail");
	}
#endif
}

static bool dns_module_init()
{
	if (!s_dns_inited)
	{
		s_mutex = lisa_mutex_create();
		if (!s_mutex)
		{
			LISA_PLY_LOGE(TAG, "create dns mutex fail");
			return false;
		}
		s_dns_head = NULL;

		s_dns_inited = true;
	}
	return true;
}

int dns_resolve(const char *host, struct sockaddr *ip, DNS_RESOLVE_FROM *from)
{
	if (!host || !ip || !from || !dns_module_init()) return -1;

	// 根据Host查询缓存
	lisa_mutex_lock(s_mutex, LISA_OS_WAIT_FOREVER);

	bool cache_hit = _qry_host(host, ip);

	lisa_mutex_unlock(s_mutex);

	// 在缓存中找到了IP
	if (cache_hit)
	{
		char ip_str[IP_MAX_LEN] = {0};
		inet_ntop(AF_INET, &((struct sockaddr_in *)ip)->sin_addr, ip_str, IP_MAX_LEN);
		LISA_PLY_LOGD(TAG, "get cache dns success, ip: %u, %s",
						((struct sockaddr_in *)ip)->sin_addr, ip_str);

		// 从缓存获取到
		*from = DNS_RESOLVE_F_CACHE;
		return 0;
	}

	// 在缓存中未找到IP, 则重新请求
	struct addrinfo hints;
	struct addrinfo *res;

	memset(&hints, 0, sizeof(struct addrinfo));

	hints.ai_family = AF_INET;
	hints.ai_socktype = SOCK_STREAM;
	LISA_PLY_LOGD(TAG, "will getaddrinfo...");
	int st = getaddrinfo(host, NULL, &hints, &res);
	if (st)
	{
		LISA_PLY_LOGE(TAG, "getaddrinfo error: %d", st);
		return -1;
	}

	char ip_str[IP_MAX_LEN] = {0};
	inet_ntop(AF_INET, &((struct sockaddr_in *)res->ai_addr)->sin_addr, ip_str, IP_MAX_LEN);
	LISA_PLY_LOGD(TAG, "getaddrinfo success, ip: %u, %s",
						((struct sockaddr_in *)res->ai_addr)->sin_addr, ip_str);
	// 复制到输出
	memcpy((struct sockaddr *)ip, (struct sockaddr *)res->ai_addr, sizeof(struct sockaddr));
	freeaddrinfo(res);

	lisa_mutex_lock(s_mutex, LISA_OS_WAIT_FOREVER);

	// 从网络获取
	*from = DNS_RESOLVE_F_NETWORK;

	// 添加到缓存
	_add_host(host, ip);

	lisa_mutex_unlock(s_mutex);

	return 0;
}

void delete_ip(const char *host)
{
	if (!host || !dns_module_init()) return;

	dns_info **link = &s_dns_head;

	lisa_mutex_lock(s_mutex, LISA_OS_WAIT_FOREVER);

	LISA_PLY_LOGD(TAG, "will del dns cache by host: %s", host);

	while (*link)
	{
		dns_info *pos = *link;
		if (strcmp(pos->host, host) == 0)
		{
			char ip_str[IP_MAX_LEN] = {0};
			inet_ntop(AF_INET, &((struct sockaddr_in*)&pos->addr)->sin_addr, ip_str, IP_MAX_LEN);
			LISA_PLY_LOGD(TAG, "del dns cache, host: %s ip: %u %s",
								host, ((struct sockaddr_in*)&pos->addr)->sin_addr.s_addr, ip_str);
			*link = pos->next;
			_release_info(pos);
			break;
		}
		link = &pos->next;
	}

	lisa_mutex_unlock(s_mutex);
}

void dns_clear_cache(void)
{
	if (!dns_module_init()) return;

	lisa_mutex_lock(s_mutex, LISA_OS_WAIT_FOREVER);

	dns_info *pos = s_dns_head;
	s_dns_head = NULL;
	while (pos)
	{
		dns_info *next = pos->next;
		_release_info(pos);
		pos = next;
	}

	lisa_mutex_unlock(s_mutex);
}

void dns_show_cache()
{
	if (!dns_module_init()) return;

	int i = 0;
	char ip_str[IP_MAX_LEN] = {0};
	uint64_t cur_time = lisa_os_get_tick_ms();
	struct sockaddr_in* addr;

	bool find = false;
	lisa_mutex_lock(s_mutex, LISA_OS_WAIT_FOREVER);

	for (dns_info *pos = s_dns_head; pos; pos = pos->next)
	{
		// 列表内有缓存IP存在
		find = true;

		addr = (struct sockaddr_in*)&pos->addr;
		inet_ntop(AF_INET, &addr->sin_addr.s_addr, ip_str, IP_MAX_LEN);

		LISA_PLY_LOGI(TAG, "[%d] host: %s, ip: %s (%u), cache time: %ums, max: %ums",
							++i,
							pos->host,
							ip_str,
							addr->sin_addr.s_addr,
							(uint32_t)(cur_time - pos->last_time),
							DNS_REFRESH_TIMEOUT);
	}

	if (!find)
	{
		LISA_PLY_LOGI(TAG, "not find dns cache item, timeout: %ums", DNS_REFRESH_TIMEOUT);
	}

	lisa_mutex_unlock(s_mutex);
}

void dns_set_timeout(uint32_t usr_timeout)
{
#if DNS_TIMEOUT_USE_VAR
	DNS_REFRESH_TIMEOUT = usr_timeout;
#endif
}

void dns_edit_ip_addr(uint32_t new_ip_addr)
{
	if (!dns_module_init()) return;

#if DNS_DEBUG_EDIT_IPADDR
	struct sockaddr_in* addr;

	lisa_mutex_lock(s_mutex, LISA_OS_WAIT_FOREVER);

	for (dns_info *pos = s_dns_head; pos; pos = pos->next)
	{
		addr = (struct sockaddr_in*)&pos->addr;
		addr->sin_addr.s_addr = new_ip_addr;
	}

	lisa_mutex_unlock(s_mutex);
#endif
}

// for CSK6 CMD, copy code to AP and run
#if 0
void shell_dns_show_cache(void)
{
	SHELL_ITEM_EXPORT("dns.show", shell_dns_show_cache, "show dns cache");

	extern void dns_show_cache();
	dns_show_cache();
}

void shell_dns_set_timeout(int timeout)
{
	SHELL_ITEM_EXPORT("dns.timeout", shell_dns_set_timeout, "set dns cache timeout");

	extern void dns_set_timeout(uint32_t usr_timeout);
	TRACE("set dns cache timeout %d", timeout);
	dns_set_timeout(timeout);
}

void shell_dns_set_ip_addr(uint32_t new_ip_addr)
{
	SHELL_ITEM_EXPORT("dns.edit", shell_dns_set_ip_addr, "edit dns cache ip");

	extern void dns_edit_ip_addr(uint32_t new_ip_addr);
	TRACE("edit ip addr to: %u", new_ip_addr);
	dns_edit_ip_addr(new_ip_addr);
}
#endif
#endif /* ONLY_OFFLINE == 0 */
