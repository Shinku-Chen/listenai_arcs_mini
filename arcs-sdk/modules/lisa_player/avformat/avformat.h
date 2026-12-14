#ifndef _LISA_PLAYER_AVFORMAT_H_
#define _LISA_PLAYER_AVFORMAT_H_

#include <stdbool.h>
#include <stdint.h>

#include "stream/url.h"

typedef enum AVCodecFormat {
	AVCodec_PCM = 0,
	AVCodec_WAV = 1,
	AVCodec_MP3 = 2,
	AVCodec_M4A_AAC = 3,
	AVCodec_AAC = 4,
	AVCodec_HLS = 5,
	AVCodec_TS = 6,
	AVCodec_OGG = 7,
	AVCodec_UNKNOW = 8,
	AVCodec_AMR_NB = 9,
} AVCodecFormat;

typedef struct AudioFormat {
	enum AVCodecFormat codec;
	uint8_t channel;
	uint8_t bits;
	uint32_t samplerate;
} AudioFormat;

typedef struct AudioFormatContext {
	AudioFormat fmt_src;
	AudioFormat fmt_dest;
} AudioFormatContext;

typedef int32_t (*data_callback)(const uint8_t *data, uint16_t size, void *arg);

typedef struct DemuxContext {
	const char *name;
	int32_t (*parse_format)(URLContext *const h, data_callback cb, void *arg);
	int32_t (*demux_data)(URLContext *const h, data_callback cb, void *arg);
	int32_t (*demux_data_interrupt)(URLContext *const h);
	/* 0: exact/legacy success; HLS >0: actual segment start in ms + 1; <0: error. */
	int32_t (*demux_seek)(URLContext *const h, uint32_t millisecond, data_callback cb, void *arg);
	int32_t (*demux_get_duration)(URLContext *const h);
	int32_t (*demux_end)(URLContext *const h);
} DemuxContext;

typedef struct DecodeContext {
	const char *name;
	void *(*decode_init)(void *const format);
	int32_t (*decode_uninit)(void *handle);
	int32_t (*decode)(void *const handle, uint8_t *buffer_in, uint32_t buffer_in_size,
			uint8_t **buffer_out, uint32_t *const buffer_out_size);
} DecodeContext;

const DemuxContext *getDemuxContext(int format);
const DecodeContext *getDecodeContext(int format);

int32_t probe_mp3(const uint8_t *buffer, uint16_t size);
int32_t probe_m4a(const uint8_t *buffer, uint16_t size);
int32_t probe_aac(const uint8_t *buffer, uint16_t size);
int32_t probe_ogg(const uint8_t *buffer, uint16_t size);
int32_t probe_hls(const uint8_t *buffer, uint16_t size);
int32_t probe_ts(const uint8_t *buffer, uint16_t size);
int32_t probe_wav(const uint8_t *buffer, uint16_t size);
int32_t probe_pcm(const uint8_t *buffer, uint16_t size);
int32_t probe_amr(const uint8_t *buffer, uint16_t size);

typedef struct PCMFormat {
	uint32_t frame_size;
	uint8_t *read_buffer;
	uint16_t channel;
	uint16_t bits;
	uint32_t sample_rate;
} PCMFormat;

typedef struct MP3Format {
	AudioFormatContext audioFormatContext;
} MP3Format;

typedef struct AACFormat {
	AudioFormatContext audioFormatContext;
} AACFormat;

typedef struct M4AFormat {
	AudioFormatContext audioFormatContext;
} M4AFormat;

typedef struct HLSFormat {
	AudioFormatContext audioFormatContext;
} HLSFormat;

typedef struct WavFormat {
	uint32_t duration;
	uint16_t channel;
	uint32_t trans_speed;
	uint32_t sample_rate;
	uint16_t bits;
} WavFormat;

typedef struct TSFormat {
	AudioFormatContext audioFormatContext;
} TSFormat;

typedef struct OGGFormat {
	AudioFormatContext audioFormatContext;
} OGGFormat;

#endif
