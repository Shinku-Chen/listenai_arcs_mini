#include "mem.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <stdint.h>
#include "player_common.h"
#include <lisa_mem.h>

static int mem_open(URLContext *h, const char *filename, int flags)
{
	MemContext *c = h->priv_data;
	if (c->addr >= 0) return AVERROR_OK;
	long addr, size;
	int ret;
	ret = sscanf(filename, "mem://addr=%ldsize=%ld", &addr, &size);
	if (ret != 2) return AVERROR_PARAM_ERR;
	c->addr = addr;
	c->filesize = size;
	c->pos = 0;
	c->seekable = 1;
	h->is_streamed = 0;
	return AVERROR_OK;
}

static int mem_read(URLContext *h, unsigned char *buf, int size)
{
	MemContext *c = h->priv_data;
	size = MIN(size, c->filesize - c->pos);
	if (size < 0) size = 0;
	if (size > 0) {
		memcpy(buf, (unsigned char *)(uintptr_t)(c->addr) + c->pos, size);
		c->pos += size;
	}
	return size;
}

static int64_t mem_seek(URLContext *h, int64_t pos, int whence)
{
	MemContext *c = h->priv_data;
	int target_pos = -1;
	switch (whence) {
		case SEEK_SET: {
			target_pos = pos;
			break;
		}
		case SEEK_CUR: {
			target_pos = c->pos + pos;
			break;
		}
		case SEEK_END: {
			target_pos = c->filesize - 1 - pos;
			break;
		}
	}
	if (target_pos >= 0 && target_pos < c->filesize) {
		c->pos = target_pos;
		return AVERROR_OK;
	}
	return AVERROR_EOF;
}

static int mem_get_handle(URLContext *h)
{
	MemContext *c = h->priv_data;
	return c->addr;
}

static long mem_get_size(URLContext *h)
{
	MemContext *c = h->priv_data;
	return c->filesize;
}

static long mem_get_pos(URLContext *h)
{
	MemContext *c = h->priv_data;
	return c->pos;
}

static int mem_close(URLContext *h)
{
	return AVERROR_OK;
}

static int mem_seekable(URLContext *h)
{
	MemContext *c = h->priv_data;
	return c->seekable;
}

const URLProtocol ff_mem_protocol = {
		.name = "mem",
		.url_open = mem_open,
		.url_read = mem_read,
		.url_seek = mem_seek,
		.url_close = mem_close,
		.url_pre_close = NULL,
		.url_open_retry = NULL,
		.url_read_pause = NULL,
		.url_get_file_handle = mem_get_handle,
		.url_get_file_size = mem_get_size,
		.url_get_file_pos = mem_get_pos,
		.url_seekable = mem_seekable,
		.priv_data_size = sizeof(MemContext),
		.hook.put = NULL,
		.hook.stop = NULL,
};

MemContext *buildMemContext()
{
	MemContext *c = (MemContext *)lisa_mem_alloc(sizeof(MemContext));
	c->addr = -1;
	c->filesize = -1;
	c->seekable = 1;
	c->pos = 0;
	return c;
}