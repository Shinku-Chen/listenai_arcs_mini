# Open-Source Porting Notes

## Scope

The practical open-source target is the source replacement for the historical
prebuilt ARCS SDK archives:

```text
arcs-sdk/modules/lisa_player/liblisa_player.a
arcs-sdk/modules/lisa_player/libplatform_track.a
```

The source repository is expected to live directly at:

```text
arcs-sdk/modules/lisa_player
```

This replaces the old module wrapper that linked `liblisa_player.a` and
`libplatform_track.a`.

## License

Lisa Player source code owned by Anhui ListenAI Co., Ltd. is released under
the Apache License 2.0. See the repository-level `LICENSE` and `NOTICE` files.
Third-party source and binary dependencies retain their original licenses and
must not be represented as Apache-2.0 components.

## Authorization Behavior

The authorization behavior remains compatible with the legacy implementation. On
`CSK6_PLATFORM` and `ARCS_PLATFORM`, authorization is considered complete by default
and no authorization timer is started. Other platforms retain the original
authorization check and timer behavior.

## Third-Party Dependencies

The historical `.gitmodules` entry points to:

```text
git@git.iflyos.cn:iflyos-firmware/third/midea-wb01-csk6/csk6/third-party.git
```

That URL is private and must not be part of the public build contract. For the ARCS
SDK source build, dependencies are resolved from sibling SDK modules instead:

- `modules/coreHTTP`
- `modules/http_ssl`
- `modules/mempool`
- `modules/mp3dec`
- `modules/speexdsp`
- `system/os`
- `system/log`

The standalone legacy CMake path still expects the old `third-party` layout. The
open-source replacement path is the ARCS SDK source build path above.

## Avformat Binary Boundary

The ARCS SDK module ships `avformat` as a binary dependency. Public source only
uses the stable ABI header and links the archive at the fixed module path:

```text
modules/lisa_player/avformat/libavformat.a
```

The archive path is fixed in the SDK module.

The SDK module does not expose avformat probe, demux, or decode implementation
files. If the archive needs to be regenerated, use the module owner's release
process and replace the file at the path above.

## CMake Integration

When the parent SDK has already loaded the ListenAI CMake extensions,
`CMakeLists.txt` detects `listenai_library_named` and switches into SDK mode. In
that mode it builds static targets named `lisa_player` and `platform_track` when
`CONFIG_SDK_MODULE_LISA_PLAYER` is enabled.

The generic install/export package path is intentionally not the primary release
path for this adaptation.

## ABI Notes

Current SDK headers expose buffer tuning APIs that were added after the older source
baseline. The open-source adaptation provides compatible symbols so the archive can
replace the prebuilt binary. Full dynamic buffering behavior should be completed by
merging the `player-buffering` implementation into this source baseline.

## Line Endings

`.gitattributes` pins source text to LF and keeps Windows batch files as CRLF. This
prevents Windows checkouts from reporting large no-op diffs caused only by line-end
normalization.

## Items Still Requiring Owner Approval

- Confirm the license and redistribution terms for the MP3 decoder merged into
  `avformat/libavformat.a`, and ship its required notice with releases.
- Audit and preserve notices for any other third-party code copied or bundled into
  the release. Dependencies supplied by the parent SDK retain their own licenses.
- Confirm `avformat/libavformat.a` is present and was generated for the target SDK
  toolchain.
- Keep test media out of the SDK module unless redistribution rights are confirmed.
- Decide whether platform-specific tracks for customer boards should be public,
  stubbed, or moved behind SDK-provided implementations.
