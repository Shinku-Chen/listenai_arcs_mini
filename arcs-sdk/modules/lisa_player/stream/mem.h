#ifndef _AUDIO_PLAYER_STREAM_MEM_H_
#define _AUDIO_PLAYER_STREAM_MEM_H_

#include "url.h"

typedef struct MemContext {
	long addr;
	int seekable;
	long filesize;
	long pos;
} MemContext;

MemContext *buildMemContext();

#endif
