# Dependency and licensing inventory

Candidates only. Each entry must be verified (maintenance, platform support, license) before adoption.

| Name | Version | License (to verify) | Purpose | Status | Redistributed | Modified |
|---|---|---|---|---|---|---|
| Catch2 | 3.7.1 | BSL-1.0 | Unit tests | In use (tests only) | No | No |
| Qt 6 | TBD | LGPL/GPL per module | Desktop UI | Candidate; per-module audit pending | TBD | No |
| PortAudio | 19.6 (system pkg) | MIT-style (verify) | Audio I/O | Prototype backend (optional); evaluation in docs/AUDIO_BACKENDS.md | TBD | No |
| RtAudio | 5.2 (system pkg) | MIT-style (verify) | Audio I/O | Prototype backend (optional); evaluation in docs/AUDIO_BACKENDS.md | TBD | No |
| libsndfile | TBD | LGPL-2.1+ | WAV/audio files | Candidate | TBD | No |
| yaml-cpp | TBD | MIT | USTX/YAML | Candidate | TBD | No |
| iconv (POSIX) | system libc | LGPL/system | CP932 decoding on POSIX | In use; Windows uses Win32 API instead | No | No |
| Worldline | TBD | TBD | Integrated UTAU-style renderer | To investigate | TBD | No |

## Project license
LVCE is distributed under **GPL-3.0-or-later**. Every dependency must be license-compatible with GPLv3 for distributed builds.
Under GPLv3, Qt modules available only under GPLv3 are compatible; the per-module Qt audit (see specification section 20.1) is still required. Candidates under LGPL, MIT and BSL-1.0 are generally GPLv3-compatible, but each must be confirmed individually before adoption.

## Decompression

No zlib/libzip dependency: `voicebank/inflate.*` is a from-scratch RFC 1951 decoder (validated
against zlib-produced fixtures and a real archive). Throughput is modest (bit-at-a-time Huffman
decoding, ~9 MB/s in a Debug build); a table-driven decoder is a possible later optimisation.
