#ifndef _KFIFO_HEADER_H_
#define _KFIFO_HEADER_H_

#include <inttypes.h>
#include <string.h>
#include <stdlib.h>
#include <stdio.h>

//判断x是否是2的次方
#define ring_is_power_of_2(x) ((x) != 0 && (((x) & ((x) - 1)) == 0))
//取a和b中最小值
#define ring_min(a, b) (((a) < (b)) ? (a) : (b))

/*
 * 单生产者 / 单消费者 kfifo。无锁的前提是严格遵守：
 *     生产者只写 in，消费者只写 out，双方都只读对方的那个。
 * 一旦有一侧同时写两个指针，两个线程就会互相踩，实测表现为整块数据被上一块
 * 覆盖（见 ring_buffer_get 里的注释）。
 *
 * in/out 是持续递增的绝对计数，靠无符号回绕自洽，不要"清零复位"：
 *   - 长度 in - out 在 mod 2^32 下恒正确；
 *   - 偏移 in & (size-1) 也恒正确，因为 size 是 2 的幂、能整除 2^32。
 *
 * volatile 用来阻止编译器把对端可能改动的指针缓存进寄存器。
 */
struct ring_buffer
{
	uint8_t *buffer; //缓冲区
	unsigned int size; //大小
	volatile unsigned int in; //入口位置，只由生产者推进
	volatile unsigned int out; //出口位置，只由消费者推进
};

//初始化缓冲区
struct ring_buffer* ring_buffer_init(uint8_t *buffer, unsigned int size);

//释放缓冲区
void ring_buffer_free(struct ring_buffer *ring_buf);

unsigned int ring_buffer_len(const struct ring_buffer *ring_buf);

unsigned int ring_buffer_get(struct ring_buffer *ring_buf, uint8_t *buffer, unsigned int size);

unsigned int ring_buffer_put(struct ring_buffer *ring_buf, uint8_t *buffer, unsigned int size);

void ring_buffer_clear(struct ring_buffer *ring_buf);

#endif //_KFIFO_HEADER_H_