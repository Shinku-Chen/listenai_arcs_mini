#ifndef _AUDIO_PLAYER_STREAM_FILE_H_
#define _AUDIO_PLAYER_STREAM_FILE_H_

#include "url.h"

typedef struct FileContext {
	int fd;
	int blocksize;
	int seekable;
	long filesize;
	long pos;
} FileContext;

FileContext *buildFileContext();

#endif
