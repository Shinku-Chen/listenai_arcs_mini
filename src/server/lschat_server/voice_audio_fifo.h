#ifndef VOICE_AUDIO_FIFO_H
#define VOICE_AUDIO_FIFO_H

#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>

/* 16 kHz、16 位有符号单声道音频：容量为 500 ms，包含正在发送的帧。
 * 调用方负责串行访问。通过 peek/commit 将网络读写放在锁外执行，
 * 只有音频帧实际发送完成后才释放对应的缓冲空间。 */
#define VOICE_AUDIO_FIFO_CAPACITY 16000U
#define VOICE_AUDIO_PCM_FRAME_SIZE 640U

typedef struct {
    uint8_t data[VOICE_AUDIO_FIFO_CAPACITY];
    size_t head;
    size_t used;
    uint32_t epoch;
} voice_audio_fifo_t;

static inline void voice_audio_fifo_reset(voice_audio_fifo_t *fifo)
{
    fifo->head = 0;
    fifo->used = 0;
    fifo->epoch++;
}

/* 写入最新音频；空间不足时丢弃最旧数据，始终保留最新 500 ms。 */
static inline bool voice_audio_fifo_write(voice_audio_fifo_t *fifo,
                                         const uint8_t *data, size_t size)
{
    if (!data || size == 0) {
        return false;
    }

    if (size >= VOICE_AUDIO_FIFO_CAPACITY) {
        data += size - VOICE_AUDIO_FIFO_CAPACITY;
        size = VOICE_AUDIO_FIFO_CAPACITY;
        fifo->head = 0;
        fifo->used = 0;
        fifo->epoch++;
    } else if (size > VOICE_AUDIO_FIFO_CAPACITY - fifo->used) {
        size_t drop = size - (VOICE_AUDIO_FIFO_CAPACITY - fifo->used);
        fifo->head = (fifo->head + drop) % VOICE_AUDIO_FIFO_CAPACITY;
        fifo->used -= drop;
        /* 使发送任务放弃可能正在发送的旧帧，避免提交覆盖后的旧 head。 */
        fifo->epoch++;
    }

    size_t tail = (fifo->head + fifo->used) % VOICE_AUDIO_FIFO_CAPACITY;
    size_t first = VOICE_AUDIO_FIFO_CAPACITY - tail;
    if (first > size) first = size;
    memcpy(fifo->data + tail, data, first);
    memcpy(fifo->data, data + first, size - first);
    fifo->used += size;
    return true;
}

static inline size_t voice_audio_fifo_peek(const voice_audio_fifo_t *fifo,
                                          uint8_t *data, size_t size)
{
    if (!data) return 0;
    if (size > fifo->used) size = fifo->used;
    size_t first = VOICE_AUDIO_FIFO_CAPACITY - fifo->head;
    if (first > size) first = size;
    memcpy(data, fifo->data + fifo->head, first);
    memcpy(data + first, fifo->data, size - first);
    return size;
}

static inline bool voice_audio_fifo_commit(voice_audio_fifo_t *fifo,
                                           uint32_t epoch, size_t size)
{
    if (epoch != fifo->epoch || size > fifo->used) return false;
    fifo->head = (fifo->head + size) % VOICE_AUDIO_FIFO_CAPACITY;
    fifo->used -= size;
    return true;
}

#endif
