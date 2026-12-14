# AMR-NB encoder

Standalone AMR-NB encoder for 8 kHz, mono, signed 16-bit PCM. The module uses
the OpenCORE-AMR encoder imported from:

<https://github.com/BelledonneCommunications/opencore-amr>

Imported revision: `3b67218`

Enable `CONFIG_SDK_MODULE_AMR_ENCODER`. Each call consumes exactly 160 PCM
samples (20 ms) and returns one IETF AMR storage frame. To create an `.amr`
file, write `AMR_ENCODER_FILE_MAGIC` once, then append every returned frame.

```c
amr_encoder_config_t config = {
    .mode = AMR_ENCODER_MODE_1220,
    .dtx = false,
};
amr_encoder_t *encoder;
uint8_t frame[AMR_ENCODER_MAX_FRAME_SIZE];
uint32_t frame_size;

if (amr_encoder_init(&encoder, &config) == AMR_ENCODER_OK) {
    amr_encoder_encode(encoder, pcm, AMR_ENCODER_FRAME_SAMPLES,
                       frame, sizeof(frame), &frame_size);
    amr_encoder_uninit(encoder);
}
```

This module provides AMR-NB encoding only.

License: Apache-2.0. See `LICENSE`, `NOTICE`, and `patent_disclaimer.txt`.
