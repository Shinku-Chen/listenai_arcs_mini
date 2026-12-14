#ifndef _AUDIO_PLAYER_UTILS_COMMON_H_
#define _AUDIO_PLAYER_UTILS_COMMON_H_

#include <stdint.h>

#define MIN(a, b) ((a) < (b) ? (a) : (b))

#ifndef SEEK_SET
#define SEEK_SET (0)
#endif
#ifndef SEEK_CUR
#define SEEK_CUR (1)
#endif
#ifndef SEEK_END
#define SEEK_END (2)
#endif

#define MP4_BOXSIZE_SIZE    (4)  // box size: 4 bytes;
#define MP4_BOXTYPE_SIZE    (4)  // box type: 4 bytes;
#define MP4_BOXBRAND_SIZE   (4)
#define MP4_BOXHEADER_SIZE  (MP4_BOXSIZE_SIZE + MP4_BOXTYPE_SIZE)

#define MP4_FTYP_BOX_NAME  "ftyp"
#define MP4_MOOV_BOX_NAME  "moov"
#define MP4_MVHD_BOX_NAME  "mvhd"
#define MP4_TRAK_BOX_NAME  "trak"
#define MP4_TKHD_BOX_NAME  "tkhd"
#define MP4_EDTS_BOX_NAME  "edts"
#define MP4_ELST_BOX_NAME  "elst"
#define MP4_MDIA_BOX_NAME  "mdia"
#define MP4_MDHD_BOX_NAME  "mdhd"
#define MP4_HDLR_BOX_NAME  "hdlr"
#define MP4_MINF_BOX_NAME  "minf"
#define MP4_SMHD_BOX_NAME  "smhd"
#define MP4_VMHD_BOX_NAME  "vmhd"
#define MP4_DINF_BOX_NAME  "dinf"
#define MP4_DREF_BOX_NAME  "dref"
#define MP4_URL_BOX_NAME   "url "
#define MP4_URN_BOX_NAME   "urn "
#define MP4_STBL_BOX_NAME  "stbl"
#define MP4_UDTA_BOX_NAME  "udta"
#define MP4_STSD_BOX_NAME  "stsd"
#define MP4_STTS_BOX_NAME  "stts"
#define MP4_STSC_BOX_NAME  "stsc"
#define MP4_STSS_BOX_NAME  "stss"
#define MP4_STSZ_BOX_NAME  "stsz"
#define MP4_STCO_BOX_NAME  "stco"
#define MP4_AVC1_BOX_NAME  "avc1"
#define MP4_AVCC_BOX_NAME  "avcC"
#define MP4_MP4A_BOX_NAME  "mp4a"
#define MP4_ESDS_BOX_NAME  "esds"
#define MP4_FREE_BOX_NAME  "free"
#define MP4_MDAT_BOX_NAME  "mdat"
#define MP4_TREF_BOX_NAME  "tref"
#define MP4_IODS_BOX_NAME  "iods"

#define HLS_M3U8_START_EXTM3U "#EXTM3U"
#define HLS_M3U8_EXT_X_STREAM_INF "#EXT-X-STREAM-INF"
#define HLS_M3U8_EXT_X_VERSION "#EXT-X-VERSION"
#define HLS_M3U8_EXTINF "#EXTINF"
#define HLS_M3U8_EXT_X_KEY "#EXT-X-KEY"
#define HLS_M3U8_EXT_X_TARGETDURATION "#EXT-X-TARGETDURATION"
#define HLS_M3U8_EXT_X_MEDIA_SEQUENCE "#EXT-X-MEDIA-SEQUENCE"
#define HLS_M3U8_EXT_X_ENDLIST "#EXT-X-ENDLIST"
#define HLS_M3U8_EXT_X_MEDIA "#EXT-X-MEDIA"
#define HLS_M3U8_EXT_X_STREAMINF "#EXT-X-STREAM-INF"
#define HLS_M3U8_EXT_X_ALLOW_CACHE "#EXT-X-ALLOW-CACHE"

#define PCM_URL_PREFIX "stream://type=pcm"
#define PCM_URL_SUFFIX "&rate=%d&channel=%d&bits=%d"

#endif