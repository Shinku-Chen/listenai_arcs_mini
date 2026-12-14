#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "hls_format.h"
#include "lisa_mem.h"

#define LISA_PLY_LOGW(...) ((void)0)
#define LISA_PLY_LOGI(...) ((void)0)
static int reload_result;
static unsigned live_segments;

int QueueInit(SimpleQueue *q) { memset(q, 0, sizeof(*q)); return 0; }
int QueuePush(SimpleQueue *q, QueueData data)
{
	QueueNode *n = calloc(1, sizeof(*n));
	assert(n);
	n->_data = data;
	if (q->_tail) q->_tail->_next = n;
	else q->_head = n;
	q->_tail = n;
	return 0;
}
QueueData QueuePop(SimpleQueue *q)
{
	QueueNode *n = q->_head;
	if (!n) return NULL;
	QueueData data = n->_data;
	q->_head = n->_next;
	if (!q->_head) q->_tail = NULL;
	free(n);
	return data;
}
void QueueUnInit(SimpleQueue *q) { assert(!q->_head && !q->_tail); }
void mempool_free(void *p) { assert(live_segments); --live_segments; free(p); }
void lisa_mem_free(void *p) { free(p); }

/* Only playlist IO and queue/allocator operations are replaced. The seek
 * implementation and its format structures are taken from production. */
static int32_t reload_hls_playlist_into(URLContext *h, HLSFormat *fmt, HLSContext *reload)
{
	(void)h; (void)fmt;
	if (reload_result) return reload_result;
	reload->type = MEDIA_TYPE;
	reload->finished = 1;
	reload->duration_ms = 475000;
	reload->segment_size = 48;
	for (unsigned i = 0; i < 48; ++i) {
		Segment *s = calloc(1, sizeof(*s));
		assert(s);
		++live_segments;
		s->seq_no = i;
		s->duration_ms = i == 47 ? 5000 : 10000;
		assert(QueuePush(reload->queue, s) == 0);
	}
	return 0;
}

#include "hls_seek_under_test.inc"

int main(void)
{
	SimpleQueue q;
	QueueInit(&q);
	HLSContext hls = {.queue = &q, .finished = 1, .duration_ms = 475000};
	HLSFormat fmt = {.hlsContext = &hls};
	URLContext url = {.format = &fmt};
	const uint32_t targets[] = {465500, 413250, 9000, 0, 474999};
	const uint32_t landings[] = {460000, 410000, 0, 0, 470000};
	for (unsigned i = 0; i < sizeof(targets) / sizeof(targets[0]); ++i) {
		int32_t ret = demux_hls_seek(&url, targets[i], NULL, NULL);
		assert(ret > 0 && (uint32_t)ret - 1U == landings[i]);
		Segment *first = q._head->_data;
		assert(first->seq_no * 10000U == landings[i]);
	}
	unsigned retained = live_segments;
	reload_result = PLAYER_OP_FAIL;
	assert(demux_hls_seek(&url, 10000, NULL, NULL) == PLAYER_OP_FAIL);
	assert(live_segments == retained); // Failed reload preserves the old queue.
	assert(demux_hls_seek(&url, 475000, NULL, NULL) == PLAYER_DEMUX_SEEK_ERRORTIME);
	Segment *s;
	while ((s = QueuePop(&q))) mempool_free(s);
	QueueUnInit(&q);
	assert(!live_segments);
	puts("PASS: HLS actual landing at 99%, backward/zero/boundary seeks and failed reload ownership");
	return 0;
}
