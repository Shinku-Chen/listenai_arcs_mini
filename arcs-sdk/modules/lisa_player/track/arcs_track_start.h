#ifndef ARCS_TRACK_START_H
#define ARCS_TRACK_START_H

#include <stdbool.h>
#include <stdint.h>

/*
 * 长流按配置的预缓冲门限起播；有限短流收到 EOS/stop 后，环中剩余的数据
 * 已经是完整尾段，不应继续等待一个永远达不到的门限。
 */
static inline bool arcs_track_should_start(
		uint32_t buffered_bytes, uint32_t prebuffer_bytes, bool stream_finished)
{
	return buffered_bytes > 0U && (buffered_bytes >= prebuffer_bytes || stream_finished);
}

#endif /* ARCS_TRACK_START_H */
