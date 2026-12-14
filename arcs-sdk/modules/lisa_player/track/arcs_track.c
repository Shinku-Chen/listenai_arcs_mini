#include "lisa_mem.h"
#include <string.h>
#include "lisa_time.h"
#include "lisa_mutex.h"
#include "player_log.h"
#include "../utils/ring_buffer.h"
#include "lisa_thread.h"
#include "lisa_typedef.h"
#include "lisa_semaphore.h"
#include "arcs_track_fade.h"
#include "arcs_track_start.h"
#include "schedule/track/platform_track.h"

#define TAG "arcs-track"

extern void audio_play_send_pcm(char *data, int size);
extern int audio_play_reset_for_seek(uint32_t fade_out_ms);

// pcm play thread name
#define ARCS_TRACK_THREAD_NAME ("pcm_play")
// pcm play thread priority
#define ARCS_TRACK_THREAD_PRIO (LISA_OS_PRIORITY_NORMAL + 1)
// pcm play thread stack size
#ifndef ARCS_TRACK_THREAD_STACK_SIZE
#define ARCS_TRACK_THREAD_STACK_SIZE (2048)
#endif

typedef struct track_play_config
{
	// one frame size
	uint16_t one_frame_size;
	// two frame size
	uint16_t two_frame_size;
	// three frame size
	uint16_t three_frame_size;
	// four frame size
	uint16_t four_frame_size;
	// five frame size
	uint16_t five_frame_size;
	// ringbuffer size
	uint32_t ringbuffer_size;
	// ring buffer play size 4K - one frame size
	uint32_t play_size;
	// 实际输出采样率，仅用于把 ringbuffer_size 换算成时长打日志
	uint32_t samplerate;
} track_play_config_t;

typedef struct arcs_track_ctx {
	// 播放相关配置
	track_play_config_t play_cfg;
	// module start flag
	bool has_start;
	// Wait stop module flag
	bool wait_stop;
	// send buffer
	uint8_t *buffer;
	lisa_thread_t *thread;
	// ring buffer
	uint8_t *bufaddr;
	// ring buffer handle
	struct ring_buffer *ringbuf;
	// thread running flag
	bool running;
	// pcm play thread has left its loop and no longer touches ctx
	bool td_exited;
	// wait stop sem
	lisa_semaphore_t *wait_stop_sem;
	lisa_semaphore_t *flush_sem;
	// stop lock
	lisa_mutex_t *stop_lock;
	lisa_mutex_t *ring_lock;
	// Max size when play
	uint32_t play_buf_max_size;
	uint32_t configured_play_buf_max_size;
	uint32_t sample_rate;
	volatile uint32_t generation;
	volatile uint32_t flushed_generation;
	/* EOS/stop suppresses underrun reports for the final partial frame. */
	volatile uint32_t eos_received;
	uint64_t last_pcm_write_ms;
	uint32_t pcm_write_count;
	uint32_t underrun_count;
	uint64_t underrun_start_ms;
	uint64_t last_underrun_log_ms;
	int flush_result;
	uint32_t fade_in_samples;
	uint32_t fade_in_samples_left;
	// AP DAC 路径每送一帧后的目标节拍，按采样率算出（半帧时长）
	uint32_t send_delay_ms;
	// 下一帧的目标发送时刻，由 __arcs_pace_after_send() 维护
	uint64_t next_send_ms;
	// Seek 后的起播门限，按采样率折算 ARCS_TRACK_SEEK_PREBUFFER_MS
	uint32_t seek_prebuffer_bytes;
	// 播放中途欠载后的重缓冲状态与连续空环计数
	bool rebuffering;
	uint32_t underrun_streak;
} arcs_track_ctx;

#define ARCS_DAC_USE_LITE_DAC 	(0)
#define ARCS_DACE_USE_AP_DAC	(1)
#define ARCS_DAC_SYNC_AUDIO_PLAY (0)

#if ARCS_DAC_USE_LITE_DAC
#include "lite_dac.h"
#endif

#if !ARCS_DACE_USE_AP_DAC
#include "listen_spk.h"
#endif

#define ARCS_DEFAULT_RB_LEFT_SHIFT_BIT 		(12)
#define ARCS_DEFAULT_ONE_FRAME_SIZE 		(512)
#define ARCS_TRACK_DEFAULT_SAMPLERATE 		(16000)
#define ARCS_TRACK_DEFAULT_SAMPLERATE_ENUM 	(0)
#if defined(CONFIG_APP_PLAYER_FADE_ENABLE) && CONFIG_APP_PLAYER_FADE_ENABLE
	#define ARCS_TRACK_FADE_MS \
		((uint32_t)CONFIG_APP_PLAYER_FADE_DURATION_MS)
#elif defined(CONFIG_APP_PLAYER) && CONFIG_APP_PLAYER
	#define ARCS_TRACK_FADE_MS 			(0U)
#else
	/* Preserve the legacy Seek ramp for standalone lisa_player users. */
	#define ARCS_TRACK_FADE_MS 			(10U)
#endif
#define ARCS_TRACK_FLUSH_TIMEOUT_MS 		(3000)
#define ARCS_TRACK_UNDERRUN_REBUFFER_STREAK	(3U)
/**
 * 返回采样率
 */
__attribute__((weak)) int lisaplayer_track_samplerate_hook(unsigned char *samplerate_enum, uint16_t *one_frame_size, uint16_t *ringbuffer_shift_bit)
{
	LISA_PLY_LOGI(TAG, "Builtin samplerate: %d, index: %d, one frame size: %d",
					ARCS_TRACK_DEFAULT_SAMPLERATE, ARCS_TRACK_DEFAULT_SAMPLERATE_ENUM, ARCS_DEFAULT_ONE_FRAME_SIZE);
	*samplerate_enum = ARCS_TRACK_DEFAULT_SAMPLERATE_ENUM;
	*one_frame_size = ARCS_DEFAULT_ONE_FRAME_SIZE;
	*ringbuffer_shift_bit = ARCS_DEFAULT_RB_LEFT_SHIFT_BIT;
	return ARCS_TRACK_DEFAULT_SAMPLERATE;
}

/**
 * @brief 	start cp play module
 * @param  	ctx		ARCS track handle
 */
static void __arcs_module_start(arcs_track_ctx *ctx)
{
	if (!ctx) return;

	if (!ctx->has_start) {
		LISA_PLY_LOGD(TAG, "ARCS track ready start");
		ctx->has_start = true;
		ctx->rebuffering = false;
		ctx->underrun_streak = 0U;
		ctx->play_buf_max_size = ctx->configured_play_buf_max_size;
	}
}

/**
 * @brief 	stop cp play module
 * @param  	ctx		ARCS track handle
 */
static void __arcs_module_stop(arcs_track_ctx *ctx)
{
	if (!ctx) return;

	if (ctx->has_start) {
		LISA_PLY_LOGD(TAG, "ARCS track ready stop");
		ctx->has_start = false;
	}
	ctx->rebuffering = false;
	ctx->underrun_streak = 0U;
}

static void __arcs_ring_clear(arcs_track_ctx *ctx)
{
	lisa_mutex_lock(ctx->ring_lock, LISA_OS_WAIT_FOREVER);
	ring_buffer_clear(ctx->ringbuf);
	lisa_mutex_unlock(ctx->ring_lock);
}

static bool __arcs_ring_put_if_current(arcs_track_ctx *ctx, uint32_t generation,
		const uint8_t *pcm, int len)
{
	bool accepted = false;

	lisa_mutex_lock(ctx->ring_lock, LISA_OS_WAIT_FOREVER);
	if (!ctx->wait_stop &&
		generation == __atomic_load_n(&ctx->generation, __ATOMIC_ACQUIRE) &&
		generation == __atomic_load_n(&ctx->flushed_generation, __ATOMIC_ACQUIRE)) {
		ring_buffer_put(ctx->ringbuf, (uint8_t *)pcm, len);
		ctx->last_pcm_write_ms = lisa_os_get_tick_ms();
		ctx->pcm_write_count++;
		/*
		 * 本次写入表示 PCM 供给已经恢复。清除上一段欠载的诊断状态，
		 * 否则下一次独立欠载会沿用旧的 underrun_start_ms，导致 dur
		 * 跨播放阶段累计，误报数百秒的连续欠载。
		 */
		ctx->underrun_count = 0;
		ctx->underrun_start_ms = 0;
		ctx->last_underrun_log_ms = 0;
		accepted = true;
	}
	lisa_mutex_unlock(ctx->ring_lock);
	return accepted;
}

/**
 * @brief 	停止并重置
 * @param  	ctx		context
 */
static void __arcs_logic_stop(arcs_track_ctx *ctx)
{
	// Stop Module
	__arcs_module_stop(ctx);
	// Reset flag
	ctx->wait_stop = false;
	// Clear RingBuffer
	__arcs_ring_clear(ctx);
	// Give wait sem
	lisa_semaphore_give(ctx->wait_stop_sem);
}

static void __arcs_apply_fade_in(arcs_track_ctx *ctx, int bytes)
{
	uint32_t count;
	uint32_t done;

	if (ctx == NULL || bytes <= 0 || ctx->fade_in_samples_left == 0U ||
		ctx->fade_in_samples == 0U) {
		return;
	}

	count = (uint32_t)bytes / sizeof(int16_t);
	done = ctx->fade_in_samples - ctx->fade_in_samples_left;
	count = arcs_track_apply_fade_in((int16_t *)ctx->buffer, count,
			ctx->fade_in_samples, done);
	ctx->fade_in_samples_left -= count;
}

/* Arm the same PCM ramp for a normal start and a seek restart. */
static void __arcs_arm_fade_in(arcs_track_ctx *ctx)
{
	if (ctx == NULL) {
		return;
	}

	ctx->fade_in_samples = arcs_track_fade_samples(ctx->sample_rate,
			ARCS_TRACK_FADE_MS);
	ctx->fade_in_samples_left = ctx->fade_in_samples;
}

static bool __arcs_stream_finished(arcs_track_ctx *ctx)
{
	return __atomic_load_n(&ctx->eos_received, __ATOMIC_ACQUIRE) != 0U ||
		ctx->wait_stop;
}

/**
 * @brief 	play thread func
 * @param  	arg		arcs_track_ctx
 */
/*
 * 送不出数据或环里不足一帧时的重试间隔。
 *
 * 原值 10ms 相对帧周期太长：512 字节一帧在 16kHz 下是 16ms，48kHz 下只有 5.3ms。
 * 睡 10ms 意味着上游已经把数据放进环里了，本线程还要继续空等大半帧甚至两帧，
 * 白白把欠载拉长；48kHz 下更是单次睡眠就超过一帧，本身就成了欠载来源。
 *
 * 取 4ms：小于 16kHz 的帧周期，也小于 48kHz 的 5.3ms，同时避免退化成忙等。
 */
#define ARCS_TRACK_RETRY_DELAY_MS 4

/*
 * AP DAC 路径每送一帧后的睡眠时长。
 *
 * audio_play_send_pcm() 没有返回值，下游（ACMF -> tunner -> AP -> DAC 驱动）
 * 在 DAC 队列未满时也不会阻塞，送数节奏完全由这里的睡眠决定。原先固定睡
 * ARCS_TRACK_RETRY_DELAY_MS：48kHz 下一帧 512 字节只有 5.33ms，4ms 睡眠加
 * tick 取整和写入耗时后，实测送数只有实时的 91%~100%，DAC 待播队列始终是
 * 0/16，每秒补 1~5 块 16ms 静音，听感就是持续的"卡卡"声。
 *
 * 改为按采样率取一帧时长的一半（下限 1ms）：送数约为实时的 2 倍，DAC 队列
 * 满后由 tunner 写 DAC 时持锁阻塞形成反压，队列里始终留有余量。
 * 16kHz 为 8ms，24kHz 为 5ms，48kHz 为 2ms。
 */
static uint32_t __arcs_send_delay_ms(uint32_t sample_rate, uint16_t frame_bytes)
{
	uint64_t bytes_per_sec = (uint64_t)sample_rate * sizeof(int16_t);
	uint32_t delay_ms;

	if (bytes_per_sec == 0U) {
		return ARCS_TRACK_RETRY_DELAY_MS;
	}
	/* 帧时长(ms) / 2 = frame_bytes * 1000 / bytes_per_sec / 2 */
	delay_ms = (uint32_t)(((uint64_t)frame_bytes * 1000U) / (bytes_per_sec * 2U));
	return delay_ms == 0U ? 1U : delay_ms;
}

/*
 * Seek 后的起播门限。原先固定两帧（512 字节一帧，48kHz 下只有 10.7ms），
 * 新位置的数据还在建连和解码时 track 就开播，环立刻被抽空，实测 seek 后
 * 连续 underrun、解码队列反复取空，听感是拖动进度条后一阵卡顿。
 * 改为按采样率折算的时长，按帧对齐，至少两帧。
 */
#define ARCS_TRACK_SEEK_PREBUFFER_MS 100U

static uint32_t __arcs_seek_prebuffer_bytes(uint32_t sample_rate, uint16_t frame_bytes)
{
	uint32_t bytes = (uint32_t)(((uint64_t)sample_rate * sizeof(int16_t) *
			ARCS_TRACK_SEEK_PREBUFFER_MS) / 1000U);

	if (frame_bytes != 0U) {
		bytes -= bytes % frame_bytes;
		if (bytes < (uint32_t)frame_bytes * 2U) {
			bytes = (uint32_t)frame_bytes * 2U;
		}
	}
	return bytes;
}

#define ARCS_TRACK_EXIT_POLL_MS 10
/* 每等待 1s 告警一次 */
#define ARCS_TRACK_EXIT_WARN_COUNT (1000 / ARCS_TRACK_EXIT_POLL_MS)

/*
 * track 环形缓冲欠载上报。
 *
 * 环被抽空时下面会往输出补零，波形上是一段静音，听感是"卡一下"。原先只有 LOGV，
 * 等于什么都看不到，问题只能靠上板听——实测 scanpen 在 4096 字节（16kHz 下 128ms）
 * 的默认缓冲下，语音中间会出现 164~340ms 的静音断口。
 *
 * 提到 LOGE 并把缓冲深度和该调的配置项名直接写进日志，开发者一眼能知道调哪里。
 * 缓冲时长随采样率反比缩水（4096 字节：16kHz 128ms / 24kHz 85ms / 48kHz 43ms），
 * 所以换采样率后最容易在这里暴露。
 *
 * 限频 1 秒：欠载一旦发生往往是连续的，逐帧打会把日志刷爆、反过来加重欠载。
 */
static void __arcs_report_underrun(struct arcs_track_ctx *ctx, const char *what,
		uint32_t missing_bytes)
{
	uint32_t now = (uint32_t)lisa_os_get_tick_ms();
	uint32_t rb_bytes = ctx->play_cfg.ringbuffer_size;
	uint32_t buffered;
	uint32_t underrun_count;
	uint32_t underrun_duration_ms;
	uint32_t pcm_write_count;
	uint64_t last_pcm_write_ms;

	/*
	 * last_pcm_write_ms 是 64 位值，在 PCM 写入路径中同样由 ring_lock
	 * 保护。欠载日志必须在同一把锁下取快照，避免 32 位 RISC-V 上读到
	 * 撕裂的时间戳或与计数器不一致的数据。
	 */
	lisa_mutex_lock(ctx->ring_lock, LISA_OS_WAIT_FOREVER);
	buffered = (uint32_t)ring_buffer_len(ctx->ringbuf);
	ctx->underrun_count++;
	if (ctx->underrun_start_ms == 0U) {
		ctx->underrun_start_ms = now;
	}
	if (ctx->last_underrun_log_ms != 0U &&
		(now - (uint32_t)ctx->last_underrun_log_ms) < 1000U) {
		lisa_mutex_unlock(ctx->ring_lock);
		return;
	}
	underrun_count = ctx->underrun_count;
	underrun_duration_ms = now - (uint32_t)ctx->underrun_start_ms;
	last_pcm_write_ms = ctx->last_pcm_write_ms;
	pcm_write_count = ctx->pcm_write_count;

	ctx->underrun_count = 0U;
	ctx->underrun_start_ms = now;
	ctx->last_underrun_log_ms = now;
	lisa_mutex_unlock(ctx->ring_lock);

	LISA_PLY_LOGE(TAG,
		"%s n=%u miss=%u buf=%u/%u age=%ums w=%u dur=%ums",
		what, underrun_count, missing_bytes, buffered, rb_bytes,
		(unsigned)(last_pcm_write_ms == 0U ? 0U :
			now - (uint32_t)last_pcm_write_ms),
		(unsigned)pcm_write_count, (unsigned)underrun_duration_ms);
}

/*
 * 送完一帧后的节奏控制。
 *
 * 目标周期取半帧（send_delay_ms），不是整帧：源端必须跑得比实时快，真正的
 * 速率由下游反压决定（audio_play_send_pcm -> acmf_handle_write，PCM ring 满时
 * 阻塞重试）。取整帧会把供给精确锁在 1.000 倍实时，而 A2DP 汇端按自己的硬件
 * 定时器走，实测 44 包/秒对 43.07 包/秒，快 2.2%，缓冲照样被单调抽空。
 *
 * 用绝对时刻累加而不是睡固定值，是为了把本帧的实际开销一并扣掉。
 * acmf_handle_write 里含 48k->44.1k 重采样、单声道->立体声上混和多把全局
 * 互斥锁；CPU 紧张时单帧墙钟耗时实测 2.48 ms（其中约 2.0 ms 是等 CPU，真实
 * 计算只有 0.5 ms），已经接近半帧的 2.67 ms。固定睡眠对这个增长零免疫：
 * 实测帧周期 5.27 ms 对帧时长 5.333 ms，供给掉到 1.01 倍实时，低于汇端需要的
 * 1.022 倍，PCM ring 在约 50 秒内被抽空，编码线程开始补静音，听感是杂音。
 *
 * 落后于节拍时不睡（差值不足 1 ms 自然就是 0 ms）：宁可少让出一次 CPU，
 * 也要保住供给速率。空转风险有限——环里没数据时走上面的 underrun 分支，
 * 那里仍按 send_delay_ms 休眠；环里有数据时下游 ring 填满后写入会阻塞。
 *
 * 欠账只保留一个周期：超出就重新对齐，避免一次卡顿后连续满速发送形成突发。
 */
static void __arcs_pace_after_send(arcs_track_ctx *ctx)
{
	uint64_t now;

	if (ctx->send_delay_ms == 0U) {
		return;
	}

	ctx->next_send_ms += ctx->send_delay_ms;
	now = lisa_os_get_tick_ms();

	if (ctx->next_send_ms > now) {
		uint64_t wait = ctx->next_send_ms - now;

		/* 正常不会超过一个周期；时钟异常时夹住，避免长睡卡住播放。 */
		if (wait > (uint64_t)ctx->send_delay_ms) {
			wait = (uint64_t)ctx->send_delay_ms;
			ctx->next_send_ms = now + wait;
		}
		lisa_thread_mdelay((uint32_t)wait);
	} else if (now - ctx->next_send_ms > (uint64_t)ctx->send_delay_ms) {
		ctx->next_send_ms = now;
	}
}

static void __arcs_pcm_play_td(void *arg)
{
	arcs_track_ctx *ctx = (arcs_track_ctx *)arg;
	track_play_config_t *play_cfg = &(ctx->play_cfg);

	int remain_len = 0;
	int rlen = 0;
	int w_ret = 0;
	while (ctx->running) {
		uint32_t generation = __atomic_load_n(&ctx->generation, __ATOMIC_ACQUIRE);
		if (generation !=
			__atomic_load_n(&ctx->flushed_generation, __ATOMIC_ACQUIRE)) {
			__arcs_module_stop(ctx);
			LISA_PLY_LOGI(TAG, "seek flush generation=%u", generation);
			/* 输出侧重置已由播放器控制线程完成，此处只清理 Track 内部状态。 */
			ctx->flush_result = 0;
			lisa_mutex_lock(ctx->ring_lock, LISA_OS_WAIT_FOREVER);
			ring_buffer_clear(ctx->ringbuf);
			memset(ctx->buffer, 0, ctx->play_cfg.one_frame_size);
			ctx->play_buf_max_size = arcs_track_seek_prebuffer_bytes(
					ctx->configured_play_buf_max_size,
					ctx->seek_prebuffer_bytes);
			__arcs_arm_fade_in(ctx);
			__atomic_store_n(&ctx->eos_received, 0U, __ATOMIC_RELEASE);
			__atomic_store_n(&ctx->flushed_generation, generation, __ATOMIC_RELEASE);
			lisa_mutex_unlock(ctx->ring_lock);
			lisa_semaphore_give(ctx->flush_sem);
			continue;
		}

		remain_len = ring_buffer_len(ctx->ringbuf);

		/*
		 * 正常播放仍等到预缓冲门限，保留抗上游抖动能力。EOS/stop 到达时，
		 * 若有限短流不足门限则立即起播并排空；否则 track_stop() 会走下面
		 * 的“not start”分支，把整段尚未播放的 PCM 直接清掉。
		 */
		if (remain_len > 0 &&
			arcs_track_should_start((uint32_t)remain_len,
					ctx->play_buf_max_size, __arcs_stream_finished(ctx))) {
			// Start Module
			__arcs_module_start(ctx);
		}

		// not start, then need stop
		// clear buffer and continue
		if (!ctx->has_start && ctx->wait_stop) {
			__arcs_logic_stop(ctx);
			lisa_thread_mdelay(10);
			continue;
		}

		if (ctx->has_start) {
			if (ctx->rebuffering) {
				if (remain_len > 0 &&
					arcs_track_should_start((uint32_t)remain_len,
							ctx->play_buf_max_size, __arcs_stream_finished(ctx))) {
					ctx->rebuffering = false;
					ctx->underrun_streak = 0U;
					ctx->next_send_ms = 0U;
					lisa_mutex_lock(ctx->ring_lock, LISA_OS_WAIT_FOREVER);
					__arcs_arm_fade_in(ctx);
					lisa_mutex_unlock(ctx->ring_lock);
					LISA_PLY_LOGW(TAG, "underrun rebuffer resumed remain=%d threshold=%u eos=%u",
							remain_len, (unsigned)ctx->play_buf_max_size,
							(unsigned)__arcs_stream_finished(ctx));
				} else if (remain_len == 0 && ctx->wait_stop) {
					__arcs_logic_stop(ctx);
					continue;
				} else {
					lisa_thread_mdelay(ctx->send_delay_ms);
					continue;
				}
			}

			rlen = 0;
			if (remain_len >= play_cfg->one_frame_size) {
				ctx->underrun_streak = 0U;
				rlen = ring_buffer_get(ctx->ringbuf, ctx->buffer, play_cfg->one_frame_size);
				if (rlen < play_cfg->one_frame_size) {
					memset(ctx->buffer + rlen, 0, play_cfg->one_frame_size - rlen);

					// maybe need stop when less than one frame data
					if (ctx->wait_stop) {  // need stop
						__arcs_logic_stop(ctx);
						continue;
					}
				#ifdef LISA_PLAYER_PCM_GAP_DIAG
					/* 环里明明够一帧却读短了，同样补 0 送出。 */
					__arcs_report_underrun(ctx, "zero-fill(short-read)",
							play_cfg->one_frame_size - rlen);
				#endif
				}
			} else if (!__arcs_stream_finished(ctx)) {
				/*
				 * 流还没结束但环里不足一帧：等数据，不补 0 送出。
				 * 连续欠载达到门限时进入重缓冲，攒够 play_buf_max_size 或收到 EOS
				 * 再淡入续播，避免弱网下 16ms 碎帧反复启停导致电音/卡顿。
				 */
				__arcs_report_underrun(ctx, "underrun",
						play_cfg->one_frame_size - (uint32_t)remain_len);
				if (++ctx->underrun_streak >= ARCS_TRACK_UNDERRUN_REBUFFER_STREAK) {
					ctx->rebuffering = true;
					LISA_PLY_LOGW(TAG, "underrun rebuffer enter remain=%d threshold=%u",
							remain_len, (unsigned)ctx->play_buf_max_size);
				}
				lisa_thread_mdelay(ctx->send_delay_ms);
				continue;
			} else if (remain_len > 0) {
				rlen = ring_buffer_get(ctx->ringbuf, ctx->buffer, play_cfg->one_frame_size);
				if (rlen < play_cfg->one_frame_size) {
					memset(ctx->buffer + rlen, 0, play_cfg->one_frame_size - rlen);
				#ifdef LISA_PLAYER_PCM_GAP_DIAG
					/* 流已结束（EOS/stop），最后的残帧补 0 送出。 */
					__arcs_report_underrun(ctx, "zero-fill(eos-tail)",
							play_cfg->one_frame_size - rlen);
				#endif
				}
			} else if (remain_len == 0) {
				if (ctx->wait_stop) {  // need stop
					__arcs_logic_stop(ctx);
					continue;
				} else {
				#ifdef LISA_PLAYER_PCM_GAP_DIAG
					/* EOS 后 stop 到来前，线程持续送整帧 0。 */
					__arcs_report_underrun(ctx, "zero-fill(eos-idle)",
							play_cfg->one_frame_size);
				#endif
					memset(ctx->buffer, 0, play_cfg->one_frame_size);
				}
			} else {
				LISA_PLY_LOGE(TAG, "invalid track buffer state");
			}

			/* Start/flush may re-arm the ramp from another task. */
			lisa_mutex_lock(ctx->ring_lock, LISA_OS_WAIT_FOREVER);
			__arcs_apply_fade_in(ctx, rlen);
			lisa_mutex_unlock(ctx->ring_lock);

			// Send PCM Data to CP
			// LISA_PLY_LOGV(TAG, "send pcm s");
		#if ARCS_DAC_USE_LITE_DAC
			uint8_t *play_buf = NULL;
			int buf_sample = lite_dac_get_buf(&play_buf, (uint32_t)portMAX_DELAY);
			if (buf_sample) {
				memcpy(play_buf, ctx->buffer, play_cfg->one_frame_size);
				w_ret = lite_dac_write(play_buf, (play_cfg->one_frame_size >> 1), (uint32_t)portMAX_DELAY);
			}
		#else
			#if ARCS_DACE_USE_AP_DAC
				audio_play_send_pcm((char *)ctx->buffer, play_cfg->one_frame_size);
				#if ARCS_DAC_SYNC_AUDIO_PLAY
				w_ret = play_cfg->one_frame_size;
				#else
				__arcs_pace_after_send(ctx);
				w_ret = play_cfg->one_frame_size;
				#endif
			
			#else
				w_ret = listen_spk_write(ctx->buffer, play_cfg->one_frame_size);
				// w_ret = lite_dac_write(ctx->buffer, play_cfg->one_frame_size, poxMAX_DELAY);
			#endif
		#endif
			if (w_ret != play_cfg->one_frame_size) {
				lisa_thread_mdelay(ARCS_TRACK_RETRY_DELAY_MS);
			} else {
				// LISA_PLY_LOGV(TAG, "send pcm e");
			}
		} else {
			lisa_thread_mdelay(ARCS_TRACK_RETRY_DELAY_MS);
		}
	}

	/* 发布退出后 uninit 会立即释放 ctx，此后不得再访问。 */
	__atomic_store_n(&ctx->td_exited, true, __ATOMIC_RELEASE);
}

int arcs_track_init(struct audio_track_s *h, dev_config_t *out_cfg)
{
	LISA_PLY_LOGD(TAG, "arcs track init [in]");
	platform_track_t *handle = (platform_track_t *)h;

	unsigned char samplerate_index = ARCS_TRACK_DEFAULT_SAMPLERATE_ENUM;
	uint16_t one_frame_size = ARCS_DEFAULT_ONE_FRAME_SIZE;
	uint16_t left_shift_bit = ARCS_DEFAULT_RB_LEFT_SHIFT_BIT;
	int samplerate = lisaplayer_track_samplerate_hook(&samplerate_index, &one_frame_size, &left_shift_bit);

	arcs_track_ctx *ctx = NULL;
	ctx = (arcs_track_ctx *)lisa_mem_sram_calloc(1, sizeof(arcs_track_ctx));
	if (!ctx) {
		goto ERR_INIT;
	}
	ctx->has_start = false;

	ctx->play_cfg.one_frame_size = one_frame_size;
	ctx->play_cfg.two_frame_size = one_frame_size << 1;
	ctx->play_cfg.three_frame_size = one_frame_size << 2;
	ctx->play_cfg.four_frame_size = one_frame_size << 3;
	ctx->play_cfg.five_frame_size = one_frame_size << 4;
	ctx->play_cfg.ringbuffer_size = (1 << left_shift_bit);
	ctx->play_cfg.samplerate = (uint32_t)samplerate;
	ctx->play_cfg.play_size = ctx->play_cfg.ringbuffer_size - one_frame_size;

	LISA_PLY_LOGD(TAG, "arcs track param, track buf: %d, play buf: %d, track td stack: %d",
						ctx->play_cfg.ringbuffer_size, ctx->play_cfg.play_size, ARCS_TRACK_THREAD_STACK_SIZE);
	
	ctx->buffer = lisa_mem_sram_alloc(ctx->play_cfg.one_frame_size);
	if (!(ctx->buffer)) {
		goto ERR_INIT;
	}

	// malloc ring buffer momory
	ctx->bufaddr = (uint8_t *)lisa_mem_sram_alloc(ctx->play_cfg.ringbuffer_size);
	if (!ctx->bufaddr) {
		goto ERR_INIT;
	}
	// create ring buffer object
	ctx->ringbuf = ring_buffer_init(ctx->bufaddr, ctx->play_cfg.ringbuffer_size);
	if (!ctx->ringbuf) {
		goto ERR_INIT;
	}

#if ARCS_DAC_USE_LITE_DAC
	int dac_ret = -1;
	if (lite_dac_init() != 0) {
		LISA_PLY_LOGE(TAG, "dac init fail");
		goto ERR_INIT;
	}

	dac_aud_t aud = { .rate = samplerate };

	if (lite_dac_ctrl(ADAC_CTRL_AUD_CFG, &aud) != 0) {
		LISA_PLY_LOGE(TAG, "dac config fail");
		goto ERR_INIT;
	}

	if (lite_dac_ctrl(ADAC_CTRL_START, NULL) != 0) {
		LISA_PLY_LOGE(TAG, "dac start fail");
		goto ERR_INIT;
	}
#else
	#if ARCS_DACE_USE_AP_DAC
		// use AP ADC, nothing
	#else
		// cp play module config
		if (listen_spk_config(samplerate) != 0) {
			LISA_PLY_LOGE(TAG, "play module config fail");
			goto ERR_INIT;
		}

		// start dac
		listen_spk_start();
	#endif
#endif

	ctx->wait_stop_sem = lisa_semaphore_create(1);
	if(!ctx->wait_stop_sem) {
		goto ERR_INIT;
	}

	ctx->stop_lock = lisa_mutex_create();
	if(!ctx->stop_lock) {
		goto ERR_INIT;
	}
	ctx->ring_lock = lisa_mutex_create();
	if(!ctx->ring_lock) {
		goto ERR_INIT;
	}
	ctx->flush_sem = lisa_semaphore_create(1);
	if(!ctx->flush_sem) {
		goto ERR_INIT;
	}

	ctx->play_buf_max_size = ctx->play_cfg.play_size;
	ctx->configured_play_buf_max_size = ctx->play_cfg.play_size;
	ctx->sample_rate = (uint32_t)samplerate;
	ctx->send_delay_ms = __arcs_send_delay_ms(ctx->sample_rate, one_frame_size);
	ctx->seek_prebuffer_bytes = __arcs_seek_prebuffer_bytes(ctx->sample_rate, one_frame_size);
	LISA_PLY_LOGI(TAG, "send delay %ums seek prebuffer %uB (rate=%d frame=%u)",
			(unsigned)ctx->send_delay_ms, (unsigned)ctx->seek_prebuffer_bytes,
			samplerate, (unsigned)one_frame_size);

	// create pcm play thread
	ctx->running = true;
	lisa_thread_attr_t attr = {
			.name = (uint8_t *)ARCS_TRACK_THREAD_NAME,
			.priority = ARCS_TRACK_THREAD_PRIO,
			.stack_size = ARCS_TRACK_THREAD_STACK_SIZE,
	};
	ctx->thread = lisa_thread_create(&attr, __arcs_pcm_play_td, ctx);
	if (ctx->thread == NULL) {
		ctx->running = false;
		goto ERR_INIT;
	}

	// assign out param
	out_cfg->sample_rate = samplerate;
	out_cfg->channel = 1;
	out_cfg->quality = 0;
	handle->usr_ctx = (void *)ctx;

	LISA_PLY_LOGD(TAG, "arcs track init [out]");
	return 0;

ERR_INIT:
	if (ctx) {
		if (ctx->buffer) lisa_mem_sram_free(ctx->buffer);
		if (ctx->ringbuf) ring_buffer_free(ctx->ringbuf);
		if (ctx->bufaddr) lisa_mem_sram_free(ctx->bufaddr);
		if (ctx->wait_stop_sem) lisa_semaphore_delete(ctx->wait_stop_sem);
		if (ctx->stop_lock) lisa_mutex_delete(ctx->stop_lock);
		if (ctx->ring_lock) lisa_mutex_delete(ctx->ring_lock);
		if (ctx->flush_sem) lisa_semaphore_delete(ctx->flush_sem);
		lisa_mem_sram_free(ctx);
	}
	LISA_PLY_LOGE(TAG, "arcs_track_init failed");
	return -1;
}

int arcs_track_uninit(struct audio_track_s *h)
{
	LISA_PLY_LOGD(TAG, "arcs track uninit [in]");
	platform_track_t *handle = (platform_track_t *)h;
	if (!handle || !(handle->usr_ctx)) return -1;

	arcs_track_ctx *ctx = (arcs_track_ctx *)(handle->usr_ctx);
	if (!ctx) return -1;

	// Quit Thread
	ctx->running = false;
	/* 等 PCM 线程真正退出再释放：它可能阻塞在各通道共享的输出写锁上，
	 * 固定延时后释放 buffer/ringbuf/ctx 会被仍在运行的线程访问。 */
	uint32_t wait_count = 0;
	while (!__atomic_load_n(&ctx->td_exited, __ATOMIC_ACQUIRE)) {
		lisa_thread_mdelay(ARCS_TRACK_EXIT_POLL_MS);
		wait_count++;
		if (wait_count % ARCS_TRACK_EXIT_WARN_COUNT == 0) {
			LISA_PLY_LOGW(TAG, "pcm play thread still running after %u ms",
					(unsigned)(wait_count * ARCS_TRACK_EXIT_POLL_MS));
		}
	}
	// Stop Moduele
	__arcs_module_stop(ctx);
	if (ctx->buffer) lisa_mem_sram_free(ctx->buffer);
	if (ctx->ringbuf) ring_buffer_free(ctx->ringbuf);
	if (ctx->bufaddr) lisa_mem_sram_free(ctx->bufaddr);
	if (ctx->wait_stop_sem) lisa_semaphore_delete(ctx->wait_stop_sem);
	if (ctx->stop_lock) lisa_mutex_delete(ctx->stop_lock);
	if (ctx->ring_lock) lisa_mutex_delete(ctx->ring_lock);
	if (ctx->flush_sem) lisa_semaphore_delete(ctx->flush_sem);
	lisa_mem_sram_free(ctx);
	return 0;
}

int arcs_track_write_generation(struct audio_track_s *h, const uint8_t *pcm,
		int len, uint32_t generation)
{
	platform_track_t *handle = (platform_track_t *)h;
	if (!handle || !handle->usr_ctx) return -1;
	arcs_track_ctx *ctx = (arcs_track_ctx *)(handle->usr_ctx);

	/* lisa_track uses a zero-length write to signal normal stream completion. */
	if (len <= 0) {
		lisa_mutex_lock(ctx->ring_lock, LISA_OS_WAIT_FOREVER);
		if (generation == __atomic_load_n(&ctx->generation, __ATOMIC_ACQUIRE) &&
			generation == __atomic_load_n(&ctx->flushed_generation, __ATOMIC_ACQUIRE)) {
			__atomic_store_n(&ctx->eos_received, 1U, __ATOMIC_RELEASE);
		}
		lisa_mutex_unlock(ctx->ring_lock);
		return 0;
	}

	track_play_config_t *play_cfg = &(ctx->play_cfg);
	while (!ctx->wait_stop && ctx->running &&
		generation == __atomic_load_n(&ctx->generation, __ATOMIC_ACQUIRE) &&
		generation != __atomic_load_n(&ctx->flushed_generation, __ATOMIC_ACQUIRE)) {
		lisa_thread_mdelay(1);
	}
	if (ctx->wait_stop ||
		generation != __atomic_load_n(&ctx->generation, __ATOMIC_ACQUIRE) ||
		generation != __atomic_load_n(&ctx->flushed_generation, __ATOMIC_ACQUIRE)) {
		LISA_PLY_LOGD(TAG, "track wait stop, ignore write audio");
		return 0;
	}

	if (ctx && ctx->ringbuf) {
		if(!ctx->has_start) {
			LISA_PLY_LOGV(TAG, "play module not start");
		}

#if 1
		// 剩余空间
		int remain_len = ctx->play_cfg.ringbuffer_size - ring_buffer_len(ctx->ringbuf);
		if (len <= remain_len) {
			(void)__arcs_ring_put_if_current(ctx, generation, pcm, len);
		} else {
			int left = len;
			int index = 0;
			while (left > 0) {
				if (ctx->wait_stop ||
					generation != __atomic_load_n(&ctx->generation, __ATOMIC_ACQUIRE) ||
					generation != __atomic_load_n(&ctx->flushed_generation, __ATOMIC_ACQUIRE)) {
					LISA_PLY_LOGW(TAG, "play wait stop, break write data");
					break;
				}
				if (left <= remain_len) {
					(void)__arcs_ring_put_if_current(ctx, generation,
							pcm + index, left);
					break;
				} else {
					if (remain_len >= play_cfg->five_frame_size) {
						(void)__arcs_ring_put_if_current(ctx, generation,
								pcm + index, play_cfg->five_frame_size);
						left -= play_cfg->five_frame_size;
						index += play_cfg->five_frame_size;
					} else if (remain_len >= play_cfg->four_frame_size) {
						(void)__arcs_ring_put_if_current(ctx, generation,
								pcm + index, play_cfg->four_frame_size);
						left -= play_cfg->four_frame_size;
						index += play_cfg->four_frame_size;
					} else if (remain_len >= play_cfg->three_frame_size) {
						(void)__arcs_ring_put_if_current(ctx, generation,
								pcm + index, play_cfg->three_frame_size);
						left -= play_cfg->three_frame_size;
						index += play_cfg->three_frame_size;
					} else if (remain_len >= play_cfg->two_frame_size) {
						(void)__arcs_ring_put_if_current(ctx, generation,
								pcm + index, play_cfg->two_frame_size);
						left -= play_cfg->two_frame_size;
						index += play_cfg->two_frame_size;
					} else if (remain_len >= play_cfg->one_frame_size) {
						(void)__arcs_ring_put_if_current(ctx, generation,
								pcm + index, play_cfg->one_frame_size);
						left -= play_cfg->one_frame_size;
						index += play_cfg->one_frame_size;
					} else {
						lisa_thread_mdelay(10);
					}
				}
				remain_len = ctx->play_cfg.ringbuffer_size - ring_buffer_len(ctx->ringbuf);
			}
		}
#else
		int remain_len = ring_buffer_len(ctx->ringbuf);
		while ((remain_len + len) > ctx->play_cfg.ringbuffer_size) {
			lisa_thread_mdelay(10);
			remain_len = ring_buffer_len(ctx->ringbuf);
		}

		(void)__arcs_ring_put_if_current(ctx, generation, pcm, len);
#endif
	}

	return 0;
}

uint32_t arcs_track_get_generation(struct audio_track_s *h)
{
	platform_track_t *handle = (platform_track_t *)h;
	if (handle == NULL || handle->usr_ctx == NULL) {
		return 0U;
	}
	return __atomic_load_n(&((arcs_track_ctx *)handle->usr_ctx)->generation,
			__ATOMIC_ACQUIRE);
}

int arcs_track_write(struct audio_track_s *h, const uint8_t *pcm, int len)
{
	return arcs_track_write_generation(h, pcm, len,
			arcs_track_get_generation(h));
}

int arcs_track_flush(struct audio_track_s *h)
{
	platform_track_t *handle = (platform_track_t *)h;
	arcs_track_ctx *ctx;
	uint32_t generation;
	int res = -1;

	if (handle == NULL || handle->usr_ctx == NULL) {
		return -1;
	}
	ctx = (arcs_track_ctx *)handle->usr_ctx;
	/* 串行化 flush 与 stop，防止并发 flush 竞态递增 generation 导致 flush_sem 饥饿超时。 */
	lisa_mutex_lock(ctx->stop_lock, LISA_OS_WAIT_FOREVER);
	if (!ctx->running) {
		lisa_mutex_unlock(ctx->stop_lock);
		return -1;
	}

	/* Writers capture the generation on entry.  Incrementing it first makes
	 * every pre-seek writer stale, including one already waiting for space. */
	generation = __atomic_add_fetch(&ctx->generation, 1U, __ATOMIC_ACQ_REL);
	if (lisa_semaphore_take(ctx->flush_sem, ARCS_TRACK_FLUSH_TIMEOUT_MS) != LISA_OK) {
		LISA_PLY_LOGE(TAG, "wait track flush timeout");
		lisa_mutex_unlock(ctx->stop_lock);
		return -1;
	}
	if (generation ==
		__atomic_load_n(&ctx->flushed_generation, __ATOMIC_ACQUIRE)) {
		res = ctx->flush_result;
	}
	lisa_mutex_unlock(ctx->stop_lock);
	return res;
}

#define ARCS_TRACK_START_10MS_COUNT (300)
int arcs_track_start(struct audio_track_s *h)
{
	if (h) {
		platform_track_t *handle = (platform_track_t *)h;
		arcs_track_ctx *ctx = (arcs_track_ctx *)(handle->usr_ctx);
		if (ctx) {
			int wait_count = 0;
			// 前一个等待停止
			while (ctx->wait_stop && wait_count < ARCS_TRACK_START_10MS_COUNT) {
				LISA_PLY_LOGV(TAG, "wait pre track stop...");
				lisa_thread_mdelay(10);
				wait_count++;
			}

			/* First play, resume, and auto-next do not call track_flush. */
			lisa_mutex_lock(ctx->ring_lock, LISA_OS_WAIT_FOREVER);
			__atomic_store_n(&ctx->eos_received, 0U, __ATOMIC_RELEASE);
			__arcs_arm_fade_in(ctx);
			lisa_mutex_unlock(ctx->ring_lock);
		}
	}
	return 0;
}

int arcs_track_stop(struct audio_track_s *h)
{
	if (h) {
		platform_track_t *handle = (platform_track_t *)h;
		arcs_track_ctx *ctx = (arcs_track_ctx *)(handle->usr_ctx);
		lisa_mutex_lock(ctx->stop_lock, LISA_OS_WAIT_FOREVER);

		if (ctx) {
			__atomic_store_n(&ctx->eos_received, 1U, __ATOMIC_RELEASE);
			if (ctx->wait_stop) {
				LISA_PLY_LOGW(TAG, "track is waiting stop");
			} else {
				// set stop flag
				LISA_PLY_LOGD(TAG, "set wait stop flag...");
				ctx->wait_stop = true;
				if(lisa_semaphore_take(ctx->wait_stop_sem, LISA_OS_WAIT_FOREVER) != LISA_OK) {
					LISA_PLY_LOGE(TAG, "wait stop sem timeout");
				} else {
					LISA_PLY_LOGD(TAG, "track stoped");
				}
			}
		}

		ctx->play_buf_max_size = ctx->play_cfg.play_size;
		lisa_mutex_unlock(ctx->stop_lock);
	}
	return 0;
}

int arcs_track_update_running_config(struct audio_track_s *h, dev_running_config_t *config)
{
	if (h) {
		platform_track_t *handle = (platform_track_t *)h;
		arcs_track_ctx *ctx = (arcs_track_ctx *)(handle->usr_ctx);
		ctx->play_buf_max_size = config->ready_play_max_size;
		ctx->configured_play_buf_max_size = config->ready_play_max_size;
	}
	return 0;
}

void ARCS_platform_track_build(platform_track_t *track)
{
	track->base.init = arcs_track_init;
	track->base.uninit = arcs_track_uninit;
	track->base.write = arcs_track_write;
	track->base.get_generation = arcs_track_get_generation;
	track->base.write_generation = arcs_track_write_generation;
	track->base.start = arcs_track_start;
	track->base.stop = arcs_track_stop;
	track->base.flush = arcs_track_flush;
	track->base.update_running_cfg = arcs_track_update_running_config;
	track->usr_ctx = NULL;
}
