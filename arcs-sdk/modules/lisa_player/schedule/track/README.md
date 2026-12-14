# schedule/track Module

This directory defines the internal audio track interface consumed by the scheduler.

## Responsibility

The files here describe the contract between player core code and platform-specific
track implementations under the top-level `track` directory.

## Main Files

- `audio_track.h`: common audio track operations and device configuration types.
- `platform_track.h`: platform track declaration used by board-specific track code.
- `file_track.h/.c`: file-backed track implementation for test or offline output
  paths on supported builds.

## Relationship to Top-Level track

Top-level `track/*.c` files implement platform-specific audio output. This directory
defines the interface those implementations must satisfy.

```text
schedule/lisa_play.c -> schedule/lisa_track.c -> schedule/track/*.h -> track/*.c
```

## Change Guidance

- Keep the track API minimal. Every new method must be implemented by each platform
  track or guarded by platform capability checks.
- Device configuration changes should be reflected in both `audio_track.h` and the
  relevant platform implementation.
- Avoid leaking ALSA, FreeRTOS, or board-specific details into player core headers.
