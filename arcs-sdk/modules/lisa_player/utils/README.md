# utils Module

This directory contains shared utility code used across the player pipeline.

## Responsibility

`utils` provides data structures, audio sample processing helpers, logging wrappers,
and common player helpers that do not belong to one specific flow.

## Main Files

- `queue_buffer.c/.h`: queue buffer used between demux, decode, and play flows.
- `ring_buffer.c/.h`: generic ring buffer.
- `simple_queue.c/.h`: simple linked queue.
- `pcm_resample.c/.h`: SpeexDSP-based resampling helper.
- `pcm_mixer.c/.h`: PCM channel/mixing helper.
- `volume.c/.h`: software volume processing.
- `amplifier.c/.h`: PCM amplification helper.
- `player_log.c/.h`: player log level and log macro support.
- `player_utils.c/.h`: common helper functions.
- `player_common.h`: shared constants and common definitions.
- `player_list.h`: small list helper.

## Data Flow Role

Queue buffers are central to the pipeline:

```text
demux output queue -> decode input
decode output queue -> play input
```

Audio helpers are typically used in decode or track preparation paths when the
source audio format does not match device requirements.

## Change Guidance

- Be careful with buffer ownership. Many helpers operate on caller-owned memory.
- Keep allocation strategy compatible with embedded memory limits.
- Avoid adding platform-specific code here; use `lisa_porting` or `track` instead.
- For PCM transforms, document assumptions about sample width, channels, and
  interleaving.
