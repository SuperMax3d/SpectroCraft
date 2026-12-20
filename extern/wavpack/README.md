# WavPack (vendored subset)

The WavPack library, used to read and save `.wv` files (issue #304; the app's
side is `include/WavpackFile.h`).

- Upstream: https://github.com/dbry/WavPack
- Release: 5.9.0, commit 5803634a030e2a11dba602ba057b89cc34486c67
- Licence: BSD 3-Clause, `COPYING` (Copyright (c) 1998 - 2025 David Bryant)

Only the files that read and write PCM / floating point streams through
callbacks are kept, unmodified. Left out: the command-line tools, DSD, files
older than WavPack 4.0, worker threads and the assembly versions of the inner
loops (the C ones are used on every platform).

Built by `CMakeLists.txt` as the static library `wavpack`, always optimised,
warnings off. It adds about 115 KB to the executable.
