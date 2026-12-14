# AMR decoder

This module contains pure C99 AMR-NB decoder sources derived from OpenCORE AMR.
AMR-NB common routines are built once in `amr_nb_common` and are shared with
the standalone `modules/amr_encoder` target when encoding is enabled.

Upstream: <https://github.com/BelledonneCommunications/opencore-amr>

Imported revision: `3b67218`

The upstream implementation explicitly supports compiling as C. The imported
decoder and common files are content-preserving `.c` copies of those C99
sources; `src/amrnb/wrapper.c` is reduced to the decoder-only API.

License: Apache-2.0. See `LICENSE`, `NOTICE`, and `patent_disclaimer.txt`.
