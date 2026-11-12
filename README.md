# LVCE — Live Voice Coding Environment

A code-driven desktop environment for virtual vocal synthesis, musical programming, and live coding.

**Status:** early development (Phase 1 — foundations and technical validation).

## Goals
- Compose vocal performances through a dedicated musical programming language.
- Edit the same project visually (Piano Roll, Timeline, Phoneme Editor, Automation).
- Live-code while audio plays; synthesis runs outside the real-time audio callback.
- UTAU-compatible voicebanks first, with an architecture open to other backends.
- Free and local-first.

## Building
Requires CMake >= 3.25 and a C++23 compiler (GCC >= 13 or Clang >= 17; MSVC support to be validated).

```
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
```

## Layout
`include/lvce/<module>` and `src/<module>`: `core`, `lang`, `voicebank`, `phonemizer`, `render`, `audio`, `project`.
None of them depend on Qt. The desktop application target will be added in a later phase.

## Documentation
- [Project specification](docs/SPECIFICATION.md)
- [Dependency and licensing inventory](docs/DEPENDENCIES.md)
- [Audio backend evaluation](docs/AUDIO_BACKENDS.md)
- [Voicebank compatibility findings](docs/VOICEBANK_FINDINGS.md)

## License
LVCE is licensed under the GNU General Public License, version 3 or (at your option) any later version (GPL-3.0-or-later). See [LICENSE](LICENSE).

## Testing with a real voicebank
Some integration tests need a locally installed voicebank, which is never stored in the repository. Set `LVCE_TEST_VOICEBANK_TETO` to the folder containing the library's `character.txt`; otherwise those tests are skipped.
