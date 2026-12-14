#ifndef LISA_PLAYER_FILE_FATFS

#include "file.h"
#include <unistd.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <player_log.h>
#include <lisa_mem.h>
#include "player_common.h"

#define TAG "file"

static int file_open(URLContext *h, const char *filename, int flags)
{
	FileContext *c = h->priv_data;
#ifdef BUILD_CSK6
	// if (c->fd != '\0') return AVERROR_OK;
#else
	if (c->fd >= 0) return AVERROR_OK;
#endif
#ifdef BUILD_CSK6
	// int open_flag = FS_O_READ;
#else
	int open_flag = O_RDONLY;
#endif
#ifdef __WIN32__
	open_flag |= O_BINARY;
#endif
#ifdef BUILD_CSK6
	// fs_file_t_init(&(c->fd));
	// int err = fs_open(&(c->fd), filename, open_flag);
	// if (err) return AVERROR_OPEN_FAIL;
	// fs_seek(&(c->fd), 0, FS_SEEK_END);
	// c->filesize= fs_tell(&(c->fd));
	// fs_seek(&(c->fd), 0, FS_SEEK_SET);
	// c->pos = 0;
#else
	int fd = open(filename, open_flag);
	/* 平台的 POSIX 层未必遵循「失败返回 -1」的约定：ARCS SDK 的 LVFS 直接
	 * 返回负的 errno（文件不存在为 -ENOENT，即 -2）。只比较 -1 会把这些
	 * 错误码当作有效 fd 存入 c->fd 并传给后续的 lseek/read，越界访问 fd
	 * 表后跳转到无效地址。本函数其余处（第 20、124 行）判断的也是 fd < 0。 */
	if (fd < 0) return AVERROR_OPEN_FAIL;
	c->fd = fd;
	c->filesize = lseek(fd, 0, SEEK_END);
	c->pos = lseek(fd, 0, SEEK_SET);
#endif
	h->is_streamed = 0;
	return AVERROR_OK;
}

static int file_read(URLContext *h, unsigned char *buf, int size)
{
	FileContext *c = h->priv_data;
	int ret;
	int read_size = 0;
	int once_size;
	while (read_size < size) {
		once_size = MIN(size - read_size, c->blocksize);
#ifdef BUILD_CSK6
		// ret = fs_read(&(c->fd), buf + read_size, once_size);
		ret = once_size;
#else
		ret = read(c->fd, buf + read_size, once_size);
#endif
		if (ret > 0) {
			read_size += ret;
			c->pos += ret;
		} else {
			break;
		}
	}
	return read_size;
}

static int64_t file_seek(URLContext *h, int64_t pos, int whence)
{
	FileContext *c = h->priv_data;
#ifdef BUILD_CSK6
	// long ret = fs_seek(&(c->fd), pos, FS_SEEK_SET);
	// LISA_PLY_LOGE(TAG, "file_seek ret = %ld\n", ret);
	// if (ret >= 0) c->pos = ret;
	// return ret;
	return pos;
#else
	long ret = lseek(c->fd, pos, whence);
	if (ret >= 0) c->pos = ret;
	return ret;
#endif
}

static int file_get_handle(URLContext *h)
{
	FileContext *c = h->priv_data;
#ifdef BUILD_CSK6
	return 0;
#else
	return c->fd;
#endif
}

static long file_get_file_size(URLContext *h)
{
	FileContext *c = h->priv_data;
	return c->filesize;
}

static long file_get_file_pos(URLContext *h)
{
	FileContext *c = h->priv_data;
	return c->pos;
}

static int file_seekable(URLContext *h)
{
	FileContext *c = h->priv_data;
	return c->seekable;
}

static int file_close(URLContext *h)
{
	FileContext *c = h->priv_data;
#ifdef BUILD_CSK6
	// int ret = fs_close(&(c->fd));
	return 0;
#else
	if (c->fd < 0) {
		return 0;
	}
	int fd = c->fd;
	c->fd = -1;
	return close(fd);
#endif
}

const URLProtocol ff_file_protocol = {
		.name = "file",
		.url_open = file_open,
		.url_read = file_read,
		.url_seek = file_seek,
		.url_close = file_close,
		.url_pre_close = NULL,
		.url_open_retry = NULL,
		.url_read_pause = NULL,
		.url_get_file_handle = file_get_handle,
		.url_get_file_size = file_get_file_size,
		.url_get_file_pos = file_get_file_pos,
		.url_seekable = file_seekable,
		.priv_data_size = sizeof(FileContext),
		.hook.put = NULL,
};

FileContext *buildFileContext()
{
	FileContext *c = (FileContext *)lisa_mem_alloc(sizeof(FileContext));
#ifdef BUILD_CSK6
	// memset(&(c->fd), 0, sizeof(struct fs_file_t));
#else
	c->fd = -1;
#endif
	c->blocksize = 4096;
	c->filesize = -1;
	c->seekable = 1;
	c->pos = 0;
	return c;
}

#else

#include "file.h"
#include <unistd.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <player_log.h>
#include <lisa_mem.h>
#include "player_common.h"
#include "ff.h"
#define TAG "file"

static int file_open(URLContext *h, const char *filename, int flags)
{
	FileContext *c = h->priv_data;
	FIL *fp = lisa_mem_alloc(sizeof(FIL));
	FRESULT fr;
	FILINFO fno;

	c->fd = -1;

	if (fp == NULL) {
		return AVERROR_OPEN_FAIL;
	}

	memset(fp, 0, sizeof(FIL));

	fr = f_open(fp, filename, FA_READ);
	if (fr != FR_OK) {
		lisa_mem_free(fp);
		return AVERROR_OPEN_FAIL;
	}
	fr = f_stat(filename, &fno);
	if (fr != FR_OK) {
		f_close(fp);
		lisa_mem_free(fp);
		return AVERROR_OPEN_FAIL;
	}

	fr = f_lseek(fp, 0);
	if (fr != FR_OK) {
		f_close(fp);
		lisa_mem_free(fp);
		return AVERROR_OPEN_FAIL;
	}
	c->fd = (int)fp;
	c->filesize = fno.fsize;
	c->pos = 0;

	return AVERROR_OK;
}

static int file_read(URLContext *h, unsigned char *buf, int size)
{
	FileContext *c = h->priv_data;
	FRESULT fr;
	int read_size = 0;
	int once_size;

	while (read_size < size) {
		once_size = MIN(size - read_size, c->blocksize);
		int read = 0;
		fr = f_read((FIL *)c->fd, buf + read_size, once_size, &read);

		if (read > 0) {
			read_size += read;
			c->pos += read;
		} else {
			break;
		}
	}

	return read_size;
}

static int64_t file_seek(URLContext *h, int64_t pos, int whence)
{
	FRESULT fr;
	FileContext *c = h->priv_data;

	if (whence == SEEK_SET) {
		pos = 0 + pos;
	} else if (whence == SEEK_CUR) {
		pos = f_tell((FIL *)c->fd) + pos;
	} else if (whence == SEEK_END) {
		pos = f_size((FIL *)c->fd) + pos;
	} else {
		/* error */
		return 0;
	}

	fr = f_lseek((FIL *)c->fd, pos);

	if (fr == FR_OK) {
		c->pos = pos;
	}

	return c->pos;
}

static int file_get_handle(URLContext *h)
{
	FileContext *c = h->priv_data;
	return c->fd;
}

static long file_get_file_size(URLContext *h)
{
	FileContext *c = h->priv_data;
	return c->filesize;
}

static long file_get_file_pos(URLContext *h)
{
	FileContext *c = h->priv_data;
	return c->pos;
}

static int file_seekable(URLContext *h)
{
	FileContext *c = h->priv_data;
	return c->seekable;
}

static int file_close(URLContext *h)
{
	FileContext *c = h->priv_data;
	if (c->fd == -1) {
		return 0;
	}

	FRESULT fr = f_close((FIL *)c->fd);
	lisa_mem_free((void *)c->fd);
	return fr == FR_OK ? 0 : -1;
}

const URLProtocol ff_file_protocol = {
		.name = "file",
		.url_open = file_open,
		.url_read = file_read,
		.url_seek = file_seek,
		.url_close = file_close,
		.url_pre_close = NULL,
		.url_open_retry = NULL,
		.url_read_pause = NULL,
		.url_get_file_handle = file_get_handle,
		.url_get_file_size = file_get_file_size,
		.url_get_file_pos = file_get_file_pos,
		.url_seekable = file_seekable,
		.priv_data_size = sizeof(FileContext),
		.hook.put = NULL,
		.hook.stop = NULL,
};

FileContext *buildFileContext()
{
	FileContext *c = (FileContext *)lisa_mem_alloc(sizeof(FileContext));
	if (c == NULL) {
		return NULL;
	}

	c->fd = -1;
	c->blocksize = 4096;
	c->filesize = -1;
	c->seekable = 1;
	c->pos = 0;

	return c;
}
#endif
