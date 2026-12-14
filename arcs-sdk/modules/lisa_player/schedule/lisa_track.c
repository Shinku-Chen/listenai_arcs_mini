#include <stdio.h>
#include <string.h>
#include "lisa_track.h"
#include "utils/volume.h"
#include "utils/pcm_mixer.h"
#include "utils/pcm_resample.h"
#include <lisa_mem.h>
#include <lisa_time.h>
#include <player_log.h>
#include <lisa_mutex.h>
#include <lisa_semaphore.h>
#include "track/file_track.h"
#include "track/platform_track.h"
#include <lisa_typedef.h>
#include "mempool_util.h"

#define TRACK_TAG "track"

#define TRACK_ID_NONE (0)
#define TRACK_ID_START (1)
#define TRACK_ID_END (8)

#define ENERGY_MAX_THRESHOLD		(500)
#define ENERGY_AVERAGE_THRESHOLD	(200)
#define FRAME_SIZE					(16)

extern const VolumeContext volume_control_templet;
extern const ResampleContext resample_context_templet;

int _track_open(ls_track_t *handle);
int _track_close(ls_track_t *handle);

#define LS_TRACK_INST_MAX_LEN (3)

static ls_track_t* s_tracks[LS_TRACK_INST_MAX_LEN] = { NULL, NULL, NULL };
static volatile uint8_t s_track_ids = 0x00;
static volatile int8_t s_comm_hdl_index = -1;

static lisa_track_output_gain_cb_t s_output_gain_callback;

void lisa_track_set_output_gain_callback(lisa_track_output_gain_cb_t callback)
{
    __atomic_store_n(&s_output_gain_callback, callback, __ATOMIC_RELEASE);
}

/* Caller holds m_lock. Publish mute as zero gain without exporting a context
 * pointer whose lifetime could end while the sink still has queued PCM. */
static bool track_defer_gain(ls_track_t *handle)
{
    lisa_track_output_gain_cb_t callback =
        __atomic_load_n(&s_output_gain_callback, __ATOMIC_ACQUIRE);
    if (handle->m_card_name[0] != '\0' || callback == NULL) {
        return false;
    }
    callback(handle->m_vol_ctx->is_mute ? 0.0f : handle->m_vol_ctx->multiplier);
    return true;
}

int check_pcm_energy(int16_t* pcm, uint16_t size) {
	const uint32_t energy_max_threshold = (ENERGY_MAX_THRESHOLD * size) / FRAME_SIZE;
	uintmax_t total = 0;
	uint16_t pcm_energy = 0;
	for (uint16_t i = 0; i < size; i++) {
		pcm_energy = pcm[i] > 0 ? pcm[i] : -pcm[i];
		total += pcm_energy;
		if (pcm_energy >= energy_max_threshold) return 1;
	}
	if (total / size >= ENERGY_AVERAGE_THRESHOLD) return 1;
	return 0;
}

ls_track_t *lisa_track_create(const char *const card_name)
{
	int handle_index = -1;
	if (card_name == NULL || card_name[0] == '\0') {
		if (s_comm_hdl_index == -1) {
			for (int i = 0; i < LS_TRACK_INST_MAX_LEN; i++) {
				if (s_tracks[i] == NULL) {
					s_comm_hdl_index = i;
					break;
				}
			}
		}
		ls_track_t *comm_handle = s_tracks[s_comm_hdl_index];
		if (comm_handle != NULL) {
			(comm_handle->m_inst_count)++;
			return comm_handle;
		} else {
			handle_index = s_comm_hdl_index;
		}
	} else {
		for (int i = 0; i < LS_TRACK_INST_MAX_LEN; i++) {
			if (s_tracks[i] == NULL) {
				handle_index = i;
				break;
			}
		}
	}

	if (handle_index < 0 || handle_index >= LS_TRACK_INST_MAX_LEN) {
		LISA_PLY_LOGE(TRACK_TAG, "track instance full");
		return NULL;
	}

	LISA_PLY_LOGI(TRACK_TAG, "lisa track init [in]");
	ls_track_t *handle = (ls_track_t *)lisa_mem_calloc(1, sizeof(ls_track_t));
	if (!handle) {
		LISA_PLY_LOGE(TRACK_TAG, "malloc lisa track fail");
		return NULL;
	}

	handle->m_lock = (lisa_mutex_t *)lisa_mutex_create();
	if (!(handle->m_lock)) {
		LISA_PLY_LOGE(TRACK_TAG, "lisa track create lock fail");
		goto TRACK_MGR_ERR_LOCK;
	}

	handle->m_id_lock = (lisa_semaphore_t *)lisa_semaphore_create(1);
	if (!(handle->m_id_lock)) {
		LISA_PLY_LOGE(TRACK_TAG, "lisa track create id lock fail");
		goto TRACK_MGR_ERR_LOCK_2;
	}
	lisa_semaphore_give(handle->m_id_lock);

	handle->m_vol_ctx = (struct VolumeContext *)lisa_mem_alloc(sizeof(VolumeContext));
	if (!(handle->m_vol_ctx)) {
		LISA_PLY_LOGE(TRACK_TAG, "create volume ctx fail");
		goto TRACK_MGR_ERR_VOL_CREATE;
	}
	memcpy(handle->m_vol_ctx, &volume_control_templet, sizeof(VolumeContext));

	handle->m_resample_ctx =
			(struct ResampleContext *)lisa_mem_alloc(sizeof(struct ResampleContext));
	if (!(handle->m_resample_ctx)) {
		LISA_PLY_LOGE(TRACK_TAG, "create resample ctx fail");
		goto TRACK_MGR_ERR_RESAMPLE_CREATE;
	}
	memcpy(handle->m_resample_ctx, &resample_context_templet, sizeof(ResampleContext));
	handle->m_resample_init = false;
	handle->m_resample_rate = 0;
	handle->m_resample_multi = 1;
	handle->m_max_throw_size = 0;

#ifdef LISA_PLATFORM_TRACK
	handle->m_track = (audio_track_t *)lisa_mem_calloc(1, sizeof(platform_track_t));
	if (!(handle->m_track)) {
		LISA_PLY_LOGE(TRACK_TAG, "malloc platform track fail");
		goto TRACK_MGR_ERR_BUILD_TRACK;
	}
	platform_track_build((platform_track_t *)handle->m_track);
#elif CSK6_PLATFORM
	handle->m_track = (audio_track_t *)lisa_mem_calloc(1, sizeof(platform_track_t));
	if (!(handle->m_track)) {
		LISA_PLY_LOGE(TRACK_TAG, "malloc platform track fail");
		goto TRACK_MGR_ERR_BUILD_TRACK;
	}
	csk6_platform_track_build((platform_track_t *)handle->m_track);
#elif ARCS_PLATFORM
	handle->m_track = (audio_track_t *)lisa_mem_calloc(1, sizeof(platform_track_t));
	if (!(handle->m_track)) {
		LISA_PLY_LOGE(TRACK_TAG, "malloc platform track fail");
		goto TRACK_MGR_ERR_BUILD_TRACK;
	}
	ARCS_platform_track_build((platform_track_t *)handle->m_track);
#else
	handle->m_track = (audio_track_t *)lisa_mem_calloc(1, sizeof(file_track_t));
	if (!(handle->m_track)) {
		LISA_PLY_LOGE(TRACK_TAG, "malloc file track fail");
		goto TRACK_MGR_ERR_BUILD_TRACK;
	}
	file_track_build((file_track_t *)handle->m_track);
#endif

	LISA_PLY_LOGI(TRACK_TAG, "track instance %p", handle->m_track);

	handle->m_inst_count = 1;
	handle->m_owner_id = TRACK_ID_NONE;
	strcpy(handle->m_card_name, card_name);

	// 打开Audio Track
	if (_track_open(handle) != 0) {
		LISA_PLY_LOGE(TRACK_TAG, "open audio track fail");
		goto TRACK_MGR_ERR_OPEN_TRACK;
	}

	s_tracks[handle_index] = handle;
	LISA_PLY_LOGI(TRACK_TAG, "lisa track init [out]");
	return handle;

TRACK_MGR_ERR_OPEN_TRACK:
	lisa_mem_free(handle->m_track);
TRACK_MGR_ERR_BUILD_TRACK:
	lisa_mem_free(handle->m_resample_ctx);
TRACK_MGR_ERR_RESAMPLE_CREATE:
	lisa_mem_free(handle->m_vol_ctx);
TRACK_MGR_ERR_VOL_CREATE:
	lisa_semaphore_delete(handle->m_id_lock);
TRACK_MGR_ERR_LOCK_2:
	lisa_mutex_delete(handle->m_lock);
TRACK_MGR_ERR_LOCK:
	lisa_mem_free(handle);
	handle = NULL;
	return NULL;
}

void lisa_track_destory(ls_track_t *handle)
{
	if (handle) {
		if (handle->m_inst_count <= 1) {
			LISA_PLY_LOGI(TRACK_TAG, "track destory [in]");
			// 关闭Audio Track
			_track_close(handle);
			// 释放Audio Track
			if (handle->m_track) lisa_mem_free(handle->m_track);
			// 删除锁
			lisa_mutex_delete(handle->m_lock);
			lisa_semaphore_delete(handle->m_id_lock);
			if (handle->m_resample_init) {
				handle->m_resample_ctx->uninit(handle->m_resample_ctx);
			}
			// 释放Resample Ctx
			if (handle->m_resample_ctx) lisa_mem_free(handle->m_resample_ctx);
			// 释放Volume Ctx
			if (handle->m_vol_ctx) lisa_mem_free(handle->m_vol_ctx);

			for (int i = 0; i < LS_TRACK_INST_MAX_LEN; i++) {
				if (s_tracks[i] == handle) {
					s_tracks[i] = NULL;
					break;
				}
			}
			// 释放句柄
			lisa_mem_free(handle);
			handle = NULL;
			LISA_PLY_LOGI(TRACK_TAG, "track destory [out]");
		} else {
			LISA_PLY_LOGI(TRACK_TAG, "track vir destory [in]");
			(handle->m_inst_count)--;
			LISA_PLY_LOGI(TRACK_TAG, "track vir destory [out]");
		}
	}
}

struct dev_config_s *lisa_track_get_dev_cfg(ls_track_t *handle)
{
	if (handle) {
		return &(handle->m_dev_cfg);
	}
	return NULL;
}

int lisa_track_set_vol(ls_track_t *handle, int vol)
{
	if (handle && handle->m_vol_ctx) {
		// 设置音量
		lisa_mutex_lock(handle->m_lock, LISA_OS_WAIT_FOREVER);
		handle->m_vol_ctx->set_vol(handle->m_vol_ctx, vol - 100);
		(void)track_defer_gain(handle);
		lisa_mutex_unlock(handle->m_lock);
		return 0;
	}
	return -1;
}

TRACK_OWNER_ID lisa_track_gen_id(ls_track_t *handle)
{
	if (handle) {
		LISA_PLY_LOGI(TRACK_TAG, "track gen owner id...");
		lisa_mutex_lock(handle->m_lock, LISA_OS_WAIT_FOREVER);
		uint8_t id_val = 0;
		for (int id = TRACK_ID_START; id < TRACK_ID_END; id++) {
			id_val = (1 << id);
			if ((s_track_ids & id_val) != id_val) {
				s_track_ids |= id_val;
				lisa_mutex_unlock(handle->m_lock);
				LISA_PLY_LOGI(TRACK_TAG, "track gen owner id %d", id);
				return id;
			}
		}
		lisa_mutex_unlock(handle->m_lock);
		LISA_PLY_LOGW(TRACK_TAG, "track gen owner id fail, assign complete");
		return TRACK_ID_NONE;
	}
	return TRACK_ID_NONE;
}

int lisa_track_free_id(ls_track_t *handle, TRACK_OWNER_ID id)
{
	if (handle) {
		LISA_PLY_LOGI(TRACK_TAG, "track free owner id...");
		lisa_mutex_lock(handle->m_lock, LISA_OS_WAIT_FOREVER);

		uint8_t id_val = 1 << id;
		if ((s_track_ids & id_val) == id_val) {
			s_track_ids &= (~id_val);
			lisa_mutex_unlock(handle->m_lock);
			LISA_PLY_LOGI(TRACK_TAG, "track free owner id end");
			return 0;
		}

		lisa_mutex_unlock(handle->m_lock);
		LISA_PLY_LOGW(TRACK_TAG, "track free owner id fail, cant find");
		return -1;
	}
	return -1;
}

int lisa_track_take_owner(ls_track_t *handle, TRACK_OWNER_ID id)
{
	if (handle) {
		LISA_PLY_LOGI(TRACK_TAG, "try take owner by %d", id);
		lisa_semaphore_take(handle->m_id_lock, LISA_OS_WAIT_FOREVER);
		handle->m_owner_id = id;
		if (handle->m_track->start) {
			handle->m_track->start(handle->m_track);
		}
		LISA_PLY_LOGI(TRACK_TAG, "taked owner by %d", id);
		return 0;
	}
	return -1;
}

int lisa_track_give_owner(ls_track_t *handle, TRACK_OWNER_ID id)
{
	if (handle) {
		if (handle->m_owner_id == id) {
			LISA_PLY_LOGD(TRACK_TAG, "try give owner by %d", id);
			handle->m_track->stop(handle->m_track);
			handle->m_owner_id = TRACK_ID_NONE;
			lisa_semaphore_give(handle->m_id_lock);
			LISA_PLY_LOGD(TRACK_TAG, "give owner %d end", id);
		}
		return 0;
	}
	return -1;
}

static int _lisa_track_write(ls_track_t *handle, TRACK_OWNER_ID id,
		const uint8_t *data, int len, bool check_generation, uint32_t generation)
{
	if (!handle) return -1;
	// 检查Track是否创建
	if (!(handle->m_track)) {
		LISA_PLY_LOGE(TRACK_TAG, "audio track write error, track is null");
		return -1;
	}
	// 检查Audio Track是否打开
	if (!(handle->m_dev_ready)) {
		LISA_PLY_LOGE(TRACK_TAG, "audio track write error, dev not ready");
		return -1;
	}
	// 未获取到权限
	if (handle->m_owner_id != id) {
		LISA_PLY_LOGW(TRACK_TAG, "owner id %d != usr id %d", handle->m_owner_id, id);
		return 0;
	}

	// 播放完成
	if (data == NULL || len == 0) {
		LISA_PLY_LOGI(TRACK_TAG, "audio track complete");
		handle->m_track->write(handle->m_track, NULL, 0);
		return 0;
	}

	const uint16_t size = len >> 1;
	if (handle->m_max_throw_size > 0) {
		if (check_pcm_energy((int16_t *)data, size)) {
			handle->m_max_throw_size = 0;
		} else {
			handle->m_max_throw_size -= size;
			return 0;
		}
	}

	/* A route-aware sink needs raw PCM in both the Track ring and its own
	 * pending queue. Other sinks retain the existing volume implementation. */
	lisa_mutex_lock(handle->m_lock, LISA_OS_WAIT_FOREVER);
	if (!track_defer_gain(handle)) {
		handle->m_vol_ctx->process(handle->m_vol_ctx, (int16_t *)data, size);
	}
	lisa_mutex_unlock(handle->m_lock);
#ifdef LISA_PLAYER_PCM_GAP_DIAG
	if (handle->m_vol_ctx->is_mute) {
		static uint64_t s_mute_log_ms;
		static uint32_t s_mute_bytes;
		uint64_t now_ms = lisa_os_get_tick_ms();

		/* 静音最终由 volume 模块或输出 sink 清零，按秒汇总告警。 */
		s_mute_bytes += (uint32_t)len;
		if (s_mute_log_ms == 0U || now_ms - s_mute_log_ms >= 1000U) {
			LISA_PLY_LOGW(TRACK_TAG, "mute active: %u bytes", (unsigned int)s_mute_bytes);
			s_mute_log_ms = now_ms;
			s_mute_bytes = 0U;
		}
	}
#endif

	// Write data to audio card
	int ret;
	if (check_generation && handle->m_track->write_generation != NULL) {
		ret = handle->m_track->write_generation(handle->m_track,
				(uint8_t *)data, len, generation);
	} else {
		ret = handle->m_track->write(handle->m_track, (uint8_t *)data, len);
	}

	return ret;
}

int lisa_track_write(ls_track_t *handle, TRACK_OWNER_ID id, const uint8_t *data, int len)
{
	return _lisa_track_write(handle, id, data, len, false, 0U);
}

uint32_t lisa_track_get_generation(ls_track_t *handle)
{
	if (handle == NULL || handle->m_track == NULL ||
		handle->m_track->get_generation == NULL) {
		return 0U;
	}
	return handle->m_track->get_generation(handle->m_track);
}

int lisa_track_write_generation(ls_track_t *handle, TRACK_OWNER_ID id,
		const uint8_t *data, int len, uint32_t generation)
{
	return _lisa_track_write(handle, id, data, len, true, generation);
}

int lisa_track_flush(ls_track_t *handle, TRACK_OWNER_ID id)
{
	if (handle == NULL || handle->m_track == NULL) {
		return -1;
	}
	if (handle->m_owner_id != id || handle->m_track->flush == NULL) {
		return 0;
	}

	return handle->m_track->flush(handle->m_track);
}

int lisa_track_set_track_play_buf_size(ls_track_t *handle, uint32_t size)
{
	if (handle) {
		dev_running_config_t config = {
			.ready_play_max_size = size,
		};
		return handle->m_track->update_running_cfg(handle->m_track, &config);
	}
	return -1;
}

void lisa_track_set_max_throw_size(ls_track_t *handle, uint32_t time)
{
	handle->m_max_throw_size =
			((handle->m_dev_cfg.sample_rate * handle->m_dev_cfg.channel) / 1000) * time;
}

/**
 * @brief 	打开Audio Track
 * @param	handle		句柄
 * @return 	0			打开成功
 * @return 	other		打开失败
 */
int _track_open(ls_track_t *handle)
{
	if (!handle) return -1;

	if (handle->m_dev_ready) {
		LISA_PLY_LOGW(TRACK_TAG, "audio track has ready");
		return 0;
	}

	LISA_PLY_LOGI(TRACK_TAG, "audio track open...");

	dev_config_t dev_cfg = {
			.sample_rate = 44100,
			.channel = 2,
			.quality = 7,
	};
	dev_cfg.card_name[0] = '\0';

	if (handle->m_card_name[0] != '\0') {
		LISA_PLY_LOGI(TRACK_TAG, "use card name %s", handle->m_card_name);
		strcpy(dev_cfg.card_name, handle->m_card_name);
	}

	int ret = handle->m_track->init(handle->m_track, &dev_cfg);
	if (ret == 0) {
		handle->m_dev_ready = true;
		handle->m_dev_cfg = dev_cfg;
		LISA_PLY_LOGI(TRACK_TAG, "audio track open end");
		return 0;
	} else {
		LISA_PLY_LOGE(TRACK_TAG, "audio track open error");
		return -1;
	}
}

/**
 * @brief 	关闭Audio Track
 * @param	handle		句柄
 * @return 	0			关闭成功
 * @return 	other		关闭失败
 */
int _track_close(ls_track_t *handle)
{
	if (!handle) return -1;

	if (!(handle->m_dev_ready)) {
		LISA_PLY_LOGW(TRACK_TAG, "audio track has close");
		return 0;
	}

	LISA_PLY_LOGI(TRACK_TAG, "audio track close...");
	int ret = handle->m_track->uninit(handle->m_track);
	if (ret == 0) handle->m_dev_ready = false;
	LISA_PLY_LOGI(TRACK_TAG, "audio track close end");
	return (ret == 0) ? 0 : -1;
}
