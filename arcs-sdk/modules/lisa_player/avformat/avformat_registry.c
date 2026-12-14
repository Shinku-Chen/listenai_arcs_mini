#include <stddef.h>

#include "avformat.h"

extern const DemuxContext ff_pcm_demux;
extern const DemuxContext ff_wav_demux;
extern const DemuxContext ff_mp3_demux;
extern const DemuxContext ff_m4a_demux;
extern const DemuxContext ff_aac_demux;
extern const DemuxContext ff_hls_demux;
extern const DemuxContext ff_ts_demux;
extern const DemuxContext ff_amr_demux;

extern const DecodeContext ff_pcm_decode;
extern const DecodeContext ff_wav_decode;
extern const DecodeContext ff_mp3_decode;
extern const DecodeContext ff_m4a_decode;
extern const DecodeContext ff_aac_decode;
extern const DecodeContext ff_hls_decode;
extern const DecodeContext ff_ts_decode;
extern const DecodeContext ff_amr_decode;

const DemuxContext *getDemuxContext(int format)
{
	switch (format) {
	case AVCodec_PCM:
		return &ff_pcm_demux;
	case AVCodec_WAV:
		return &ff_wav_demux;
	case AVCodec_MP3:
		return &ff_mp3_demux;
	case AVCodec_M4A_AAC:
		return &ff_m4a_demux;
	case AVCodec_AAC:
		return &ff_aac_demux;
	case AVCodec_HLS:
		return &ff_hls_demux;
	case AVCodec_TS:
		return &ff_ts_demux;
	case AVCodec_AMR_NB:
		return &ff_amr_demux;
	default:
		return NULL;
	}
}

const DecodeContext *getDecodeContext(int format)
{
	switch (format) {
	case AVCodec_PCM:
		return &ff_pcm_decode;
	case AVCodec_WAV:
		return &ff_wav_decode;
	case AVCodec_MP3:
		return &ff_mp3_decode;
	case AVCodec_M4A_AAC:
		return &ff_m4a_decode;
	case AVCodec_AAC:
		return &ff_aac_decode;
	case AVCodec_HLS:
		return &ff_hls_decode;
	case AVCodec_TS:
		return &ff_ts_decode;
	case AVCodec_AMR_NB:
		return &ff_amr_decode;
	default:
		return NULL;
	}
}
