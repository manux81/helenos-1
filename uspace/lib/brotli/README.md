# Brotli for HelenOS

Decompression of data in the format Brotli, RFC 7932. Web fonts use it.

- Source: https://github.com/google/brotli, tag v1.1.0, commit
  ed738e842d2fbdf2d6459e39267a633c4a9b2f5d
- License: MIT, see LICENSE

Only the decoder is here, without the encoder and programs.

## Changes

- `src/common/shared_dictionary.c`: `mem.h` instead of `memory.h`
