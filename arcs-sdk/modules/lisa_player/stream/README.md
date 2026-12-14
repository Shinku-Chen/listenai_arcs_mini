# stream Module

This directory normalizes different audio input sources into readable stream
contexts for the player.

## Responsibility

The stream layer hides whether input data comes from a local file, HTTP/HTTPS URL,
memory buffer, or pushed stream data. Higher layers use the URL context and stream
APIs instead of directly depending on storage or network implementations.

## Main Files

- `url.c/.h`: parses URL strings and extracts protocol, format, path, and params.
- `stream.c/.h`: generic stream protocol implementation.
- `file.c/.h`: local file input.
- `http.c/.h`: HTTP input.
- `http_retry.c/.h`: retry wrapper for HTTP reads.
- `dns.c/.h`: DNS cache and resolve helpers.
- `mem.c/.h`: memory-backed input stream.

## Supported Input Styles

Typical inputs include:

- normal file paths
- HTTP/HTTPS URLs
- `stream://` style pushed PCM data
- memory-backed data paths

For pushed PCM input, the public API writes data through
`lisa_player_put_stream_data`, and the stream layer feeds it into the demux/decode
pipeline.

## Relationship to Other Modules

```text
public seturl -> url parser -> stream backend -> probe/demux
```

Demux reads from the stream layer through URL and stream contexts.

## Change Guidance

- Keep protocol parsing in `url.c`; do not duplicate URL parsing in demux or decode.
- Network behavior should stay behind `http.c` and `http_retry.c`.
- Be careful with blocking reads. Playback threads depend on predictable read
  behavior for stop, seek, and reset.
- When adding a new protocol, provide open, read, seek if supported, close, and
  interrupt behavior.
