# schedule Module

This directory contains the core player scheduler and playback pipeline control
logic. It is the main implementation layer behind the public API.

## Responsibility

`schedule` owns the player instance, message loop, module orchestration, state
transitions, and high-level error handling. It connects URL input, demux, decode,
playback, and platform track output into one controlled player lifecycle.

## Main Files

- `lisa_player.c`: implements the public player API and the internal player thread.
- `player.h`: defines `lisa_player_t`, player messages, reset reasons, and helper
  macros.
- `flow_base.c/.h`: common flow abstraction used by demux, decode, and play.
- `lisa_demux.c/.h`: creates and controls the demux flow.
- `lisa_decode.c/.h`: creates and controls the decode flow.
- `lisa_play.c/.h`: creates and controls the play flow.
- `lisa_track.c/.h`: owns the platform audio track instance and output ownership.
- `micro_player.c/.h`: lightweight player path.
- `lisa_auth.c/.h`: internal authorization gate with the legacy platform behavior.

## Runtime Model

The player is message-driven. Public APIs push commands to the player queue, and the
player thread handles commands such as prepare, play, pause, resume, stop, seek,
reset, and exit.

The primary data path is:

```text
stream/url -> demux flow -> decode flow -> play flow -> track
```

The control path is:

```text
public API -> player message queue -> player thread -> flow control
```

## Flow Interaction

`flow_base_t` provides a common interface for:

- data input and output
- start, pause, resume, stop, seek, and continue
- per-flow processing loops
- event callbacks back into the player

This common abstraction keeps demux, decode, and play controllable through the same
mechanism.

## Change Guidance

- Preserve state transition rules in `lisa_player.c`; most user-visible behavior is
  decided there.
- Treat `lisa_player_t` ownership carefully. Creation and reset paths allocate and
  free queues, semaphores, flow objects, and memory pool buffers.
- Do not call platform track functions directly from unrelated modules; go through
  `lisa_track`.
- Keep sync APIs paired with their semaphores, otherwise callers can block forever.
