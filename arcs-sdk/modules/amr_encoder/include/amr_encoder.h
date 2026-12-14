#ifndef LISTENAI_AMR_ENCODER_H
#define LISTENAI_AMR_ENCODER_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define AMR_ENCODER_SAMPLE_RATE        8000U
#define AMR_ENCODER_CHANNELS           1U
#define AMR_ENCODER_BITS_PER_SAMPLE    16U
#define AMR_ENCODER_FRAME_DURATION_MS  20U
#define AMR_ENCODER_FRAME_SAMPLES      160U
#define AMR_ENCODER_MAX_FRAME_SIZE     32U
#define AMR_ENCODER_FILE_MAGIC         "#!AMR\n"
#define AMR_ENCODER_FILE_MAGIC_SIZE    6U

typedef enum amr_encoder_mode {
	AMR_ENCODER_MODE_475 = 0,
	AMR_ENCODER_MODE_515,
	AMR_ENCODER_MODE_590,
	AMR_ENCODER_MODE_670,
	AMR_ENCODER_MODE_740,
	AMR_ENCODER_MODE_795,
	AMR_ENCODER_MODE_1020,
	AMR_ENCODER_MODE_1220,
} amr_encoder_mode_t;

typedef enum amr_encoder_error {
	AMR_ENCODER_OK = 0,
	AMR_ENCODER_INVALID_ARGUMENT = -1,
	AMR_ENCODER_NO_MEMORY = -2,
	AMR_ENCODER_CODEC_ERROR = -3,
	AMR_ENCODER_OUTPUT_TOO_SMALL = -4,
} amr_encoder_error_t;

typedef struct amr_encoder_config {
	/* Speech mode used for every encoded frame. */
	amr_encoder_mode_t mode;
	/* Enable discontinuous transmission for silence. */
	bool dtx;
} amr_encoder_config_t;

typedef struct amr_encoder amr_encoder_t;

/* Allocate and initialize an encoder instance. */
int32_t amr_encoder_init(amr_encoder_t **encoder,
		const amr_encoder_config_t *config);

/*
 * Encode exactly AMR_ENCODER_FRAME_SAMPLES signed 16-bit PCM samples.
 * output_capacity must be at least AMR_ENCODER_MAX_FRAME_SIZE bytes.
 */
int32_t amr_encoder_encode(amr_encoder_t *encoder,
		const int16_t *pcm, uint32_t pcm_samples,
		uint8_t *output, uint32_t output_capacity,
		uint32_t *output_size);

/* Reset codec history while preserving mode and DTX configuration. */
int32_t amr_encoder_reset(amr_encoder_t *encoder);

/* Release an encoder instance. NULL is accepted. */
void amr_encoder_uninit(amr_encoder_t *encoder);

#ifdef __cplusplus
}
#endif

#endif
