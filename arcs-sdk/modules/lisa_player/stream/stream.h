#ifndef __AUDIO_PLAYER_STREAM_H__
#define __AUDIO_PLAYER_STREAM_H__

#include <stdbool.h>
#include "url.h"
#include "../utils/ring_buffer.h"
#include "lisa_semaphore.h"

typedef struct StreamContext {
	// Mark end of data
	int eof;
	// Produce data length
	long put_len;
	// Consume data length
	long get_len;
	// Mark the end of putting audio
	bool put_end;
	// Mark waiting data enough
	bool wait_avail_data;
	// Mark waiting space enough
	bool wait_avail_space;
	// Memory address of storage data
	unsigned char *buf;
	// Ring buffer for storing data
	struct ring_buffer *ringbuf;
	// Put data semaphore
	lisa_semaphore_t *put_sem;
	// Get data semaphore
	lisa_semaphore_t *get_sem;
} StreamContext;

StreamContext *buildStreamContext();

#endif
