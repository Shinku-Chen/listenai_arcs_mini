# track Module

This directory contains the ARCS SDK audio output implementation.

## Responsibility

The track layer opens and configures the real playback device, writes PCM data, and
handles platform-specific drain, pause, reset, and close behavior.

## Main Files

- `arcs_track.c`: ARCS SDK track implementation.
- `CMakeLists.txt`: builds `arcs_track.c` through the ARCS SDK CMake helpers.

## Interface Boundary

The public track contract is declared in `schedule/track`. The scheduler calls
`lisa_track_*`, which delegates to the selected platform implementation.

## Adding a New Platform

1. Add a new `<platform>_track.c`.
2. Implement the operations declared by `audio_track.h` / `platform_track.h`.
3. Add source selection in `track/CMakeLists.txt`.
4. Add platform compile definitions and link libraries in the parent SDK.
5. Validate sample rate, channel, volume, underrun, stop, and close behavior.

## Change Guidance

- Keep ALSA or board-specific APIs out of scheduler code.
- Device open/write/close must tolerate stop/reset racing with playback.
- Preserve owner ID logic in `lisa_track`; it prevents multiple player instances
  from writing the same output device incorrectly.
