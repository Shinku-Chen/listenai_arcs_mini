#include "ring_buffer.h"
#include <lisa_mem.h>
#include <player_log.h>

#define TAG "ring_buffer"

//初始化缓冲区
struct ring_buffer* ring_buffer_init(uint8_t *buffer, unsigned int size)
{
	struct ring_buffer *ring_buf = NULL;
	if (!buffer)
		return NULL;
	if (!ring_is_power_of_2(size)) {
		LISA_PLY_LOGE(TAG, "size must be power of 2.");
		return NULL;
	}
	ring_buf = (struct ring_buffer *)lisa_mem_alloc(sizeof(struct ring_buffer));
    if (!ring_buf) {
		LISA_PLY_LOGE(TAG, "Failed to psram_malloc memory");
		return NULL;
	}
	ring_buf->buffer = buffer;
	ring_buf->size = size;
	ring_buf->in = 0;
	ring_buf->out = 0;
	return ring_buf;
}

//释放缓冲区
void ring_buffer_free(struct ring_buffer *ring_buf)
{
    if (ring_buf) {
	    lisa_mem_free(ring_buf);
	}
}

//缓冲区的长度
unsigned int __ring_buffer_len(const struct ring_buffer *ring_buf)
{
    return (ring_buf->in - ring_buf->out);
}

//从缓冲区中取数据
static unsigned int __ring_buffer_get(struct ring_buffer *ring_buf, unsigned char * buffer, unsigned int size)
{
	if (!ring_buf || !buffer)
		return 0;
    unsigned int len = 0;
    unsigned int out = ring_buf->out;   /* 本端独占，先取到本地 */

    size  = ring_min(size, ring_buf->in - out);
    /* 先读到 in 再读数据体，两者之间要有屏障，否则可能读到尚未发布的内容 */
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    /* first get the data from fifo->out until the end of the buffer */
    len = ring_min(size, ring_buf->size - (out & (ring_buf->size - 1)));
    memcpy(buffer, ring_buf->buffer + (out & (ring_buf->size - 1)), len);
    /* then get the rest (if any) from the beginning of the buffer */
    memcpy(buffer + len, ring_buf->buffer, size - len);
    /* 数据取完才放出空间，否则生产者可能覆盖还没读走的字节 */
    __atomic_thread_fence(__ATOMIC_RELEASE);
    ring_buf->out = out + size;
    return size;
}

//向缓冲区中存放数据
unsigned int ring_buffer_put(struct ring_buffer *ring_buf, uint8_t *buffer, unsigned int size)
{
	if (!ring_buf || !buffer)
		return 0;
    unsigned int len = 0;
    unsigned int in = ring_buf->in;     /* 本端独占，先取到本地 */

	// 计算已使用空间: used_space = in - out
	// 计算可用空间: avail_space = size - used_space
	// 避免in > size时出现无符号下溢
	unsigned int used_space = in - ring_buf->out;
	unsigned int avail_space = ring_buf->size - used_space;
	size = ring_min(size, avail_space);
    /* first put the data starting from fifo->in to buffer end */
    len = ring_min(size, ring_buf->size - (in & (ring_buf->size - 1)));

    memcpy(ring_buf->buffer + (in & (ring_buf->size - 1)), buffer, len);
    /* then put the rest (if any) at the beginning of the buffer */
    memcpy(ring_buf->buffer, buffer + len, size - len);
    /* 先把数据写完，再发布 in；顺序反了消费者会读到半写的内容 */
    __atomic_thread_fence(__ATOMIC_RELEASE);
    ring_buf->in = in + size;
    return size;
}

unsigned int ring_buffer_len(const struct ring_buffer *ring_buf)
{
    unsigned int len = __ring_buffer_len(ring_buf);
    return len;
}

unsigned int ring_buffer_get(struct ring_buffer *ring_buf, unsigned char *buffer, unsigned int size)
{
    /*
     * 这里原本在取空后做 `ring_buf->in = ring_buf->out = 0;` —— 消费者线程去写
     * 生产者独占的 in，破坏了无锁 kfifo 的不变量，是一个真实的数据损坏竞态：
     *
     *   生产者 ring_buffer_put()        消费者 ring_buffer_get()
     *   ── in=out=N（环刚被取空）────────────────────────────────
     *   算偏移 P = N & mask
     *   memcpy 数据写到 P               __ring_buffer_get 返回 0
     *                                   判定 in==out 成立
     *                                   in = out = 0      ← 抹掉生产者的进度
     *   in += size  → in 变成 size
     *   ── 此时 out=0、in=size，消费者从偏移 0 读 ──────────────
     *
     * 生产者刚写到 P 的那一块从此再也读不到，消费者读走的是偏移 0 处的**上一块**
     * 残留数据。因为这个 reset 让环几乎每次都从 0 重新开始，偏移 0 存的正好是前
     * 一块，所以现象是"某一块被前一块原样重复，总长度不变"。
     *
     * 实测证据（scanpen_20260826_215623 + tts4/dac4）：xtts 输出与送进 DAC 的
     * 数据逐样本比对，出现 3 处各 320 采样（正好一个 xtts chunk）的段落，内容与
     * 前一个 chunk 逐位相同（320/320），起点全部落在 chunk 边界上。
     *
     * 修法就是不要复位：in/out 是持续递增的绝对计数，靠无符号回绕自洽，
     * 长度和偏移的运算在回绕后依然正确（size 为 2 的幂）。
     */
    return __ring_buffer_get(ring_buf, buffer, size);
}

void ring_buffer_clear(struct ring_buffer *ring_buf)
{
    if (!ring_buf) return;

    ring_buf->in = 0;
    ring_buf->out = 0;
}
