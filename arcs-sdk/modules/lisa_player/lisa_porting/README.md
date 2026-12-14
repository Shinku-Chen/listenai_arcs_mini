# lisa_porting Module

This directory abstracts operating-system services used by the player.

## Responsibility

The player core depends on a small OS abstraction instead of directly calling
platform memory, thread, queue, semaphore, mutex, timer, and logging APIs. In the
ARCS SDK integration these APIs are supplied by the SDK.

## Provided Abstractions

- memory allocation and SRAM allocation hooks
- threads
- queues
- semaphores
- mutexes
- timers
- time/tick APIs
- logging
- common typedefs and error codes

## SDK Integration

The historical standalone porting implementations are not shipped as part of
the ARCS SDK module. The SDK build uses `system/os` and `system/log` from the
parent SDK.

## Relationship to Player Core

Most player modules include headers such as `lisa_mem.h`, `lisa_thread.h`,
`lisa_queue.h`, and `lisa_semaphore.h`. Those APIs are implemented here per OS.

## Change Guidance

- Keep public porting headers consistent with the SDK-provided implementation.
- Make timeout semantics explicit. Playback control depends heavily on queue and
  semaphore wait behavior.
- Keep allocation failure behavior predictable and logged.
