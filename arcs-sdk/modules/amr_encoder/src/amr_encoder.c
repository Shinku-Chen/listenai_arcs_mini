#include <string.h>
#include <lisa_mem.h>
#include "amr_encoder.h"
#include "amrencode.h"

struct amr_encoder {
	void *encoder_state;
	void *sid_sync_state;
	amr_encoder_mode_t mode;
	Word16 pcm_work[AMR_ENCODER_FRAME_SAMPLES];
};

int32_t amr_encoder_init(amr_encoder_t **encoder,
		const amr_encoder_config_t *config)
{
	if (!encoder) return AMR_ENCODER_INVALID_ARGUMENT;
	*encoder = NULL;
	if (!config ||
		config->mode < AMR_ENCODER_MODE_475 ||
		config->mode > AMR_ENCODER_MODE_1220) {
		return AMR_ENCODER_INVALID_ARGUMENT;
	}

	amr_encoder_t *instance = lisa_mem_calloc(1, sizeof(*instance));
	if (!instance) return AMR_ENCODER_NO_MEMORY;

	if (AMREncodeInit(&instance->encoder_state, &instance->sid_sync_state,
			config->dtx ? 1 : 0) != 0) {
		AMREncodeExit(&instance->encoder_state, &instance->sid_sync_state);
		lisa_mem_free(instance);
		return AMR_ENCODER_CODEC_ERROR;
	}

	instance->mode = config->mode;
	*encoder = instance;
	return AMR_ENCODER_OK;
}

int32_t amr_encoder_encode(amr_encoder_t *encoder,
		const int16_t *pcm, uint32_t pcm_samples,
		uint8_t *output, uint32_t output_capacity,
		uint32_t *output_size)
{
	if (!encoder || !pcm || !output || !output_size ||
		pcm_samples != AMR_ENCODER_FRAME_SAMPLES) {
		return AMR_ENCODER_INVALID_ARGUMENT;
	}
	*output_size = 0;
	if (output_capacity < AMR_ENCODER_MAX_FRAME_SIZE) {
		return AMR_ENCODER_OUTPUT_TOO_SMALL;
	}

	enum Frame_Type_3GPP frame_type = AMR_NO_DATA;
	memcpy(encoder->pcm_work, pcm, sizeof(encoder->pcm_work));
	Word16 encoded_size = AMREncode(encoder->encoder_state,
		encoder->sid_sync_state, (enum Mode)encoder->mode,
		encoder->pcm_work, output, &frame_type, AMR_TX_IETF);
	if (encoded_size <= 0 ||
		(uint32_t)encoded_size > AMR_ENCODER_MAX_FRAME_SIZE) {
		return AMR_ENCODER_CODEC_ERROR;
	}

	/* IETF storage frames require the quality bit in the table-of-contents byte. */
	output[0] |= 0x04;
	*output_size = (uint32_t)encoded_size;
	return AMR_ENCODER_OK;
}

int32_t amr_encoder_reset(amr_encoder_t *encoder)
{
	if (!encoder) return AMR_ENCODER_INVALID_ARGUMENT;
	return AMREncodeReset(encoder->encoder_state, encoder->sid_sync_state) == 0
		? AMR_ENCODER_OK : AMR_ENCODER_CODEC_ERROR;
}

void amr_encoder_uninit(amr_encoder_t *encoder)
{
	if (!encoder) return;
	AMREncodeExit(&encoder->encoder_state, &encoder->sid_sync_state);
	lisa_mem_free(encoder);
}
