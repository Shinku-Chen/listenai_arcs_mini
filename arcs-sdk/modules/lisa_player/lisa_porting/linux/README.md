# lisa_porting/linux Module

This directory implements the player OS abstraction for Linux/POSIX targets.

## Responsibility

Linux porting maps the common `lisa_*` APIs to pthreads, POSIX semaphores, timers,
malloc/free, and standard logging behavior.

## Structure

- `include/lisa_common`: common error and typedef headers.
- `include/lisa_log`: log API.
- `include/lisa_os`: memory, mutex, queue, semaphore, thread, time, and timer APIs.
- `include/queue`: queue helper interface.
- `src/lisa_os`: Linux implementations of OS primitives.
- `src/lisa_log`: Linux log implementation.
- `src/queue`: queue helper implementation.
- `CMakeLists.txt`: builds static library target `lisa_porting`.

## Usage

The root CMake build adds this directory for non-venusa Linux-style builds. The
player links against `lisa_porting` and uses its headers as the OS service layer.

## Change Guidance

- Preserve API compatibility with the ARCS SDK OS abstraction headers.
- Keep blocking behavior aligned with `LISA_OS_WAIT_FOREVER` and timeout constants.
- Timer callbacks may run asynchronously; avoid assumptions about player thread
  context inside timer callbacks.
