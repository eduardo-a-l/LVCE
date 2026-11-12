# Audio backend evaluation (Phase 1)

Status: **in progress. No backend has been selected.** This document records what has been
verified and what still needs real hardware.

## What exists
- `lvce::audio::AudioDevice` (`include/lvce/audio/device.hpp`): the internal device abstraction.
  Nothing outside `src/audio` includes PortAudio or RtAudio headers.
- Real-time callback is a plain function pointer plus user data (`AudioCallback`): no `std::function`,
  no allocation or type erasure on the audio thread.
- `CallbackMeter`: single-writer, wait-free counters (callbacks, frames, xruns, max/mean callback time,
  deadline misses = callback took longer than its buffer duration).
- Backends: `portaudio`, `rtaudio` (both optional, found through pkg-config) and `null`
  (hardware-free, driven manually; used for tests and as the basis for offline export).
- `lvce_audio_probe` (`tools/audio_probe`): lists output devices, plays a sine tone and prints callback statistics.

## Verified so far (Linux, container without sound hardware)
| Check | PortAudio 19.6 | RtAudio 5.2 |
|---|---|---|
| Builds with `-Wall -Wextra -Wpedantic -Wshadow -Wconversion -Werror` | yes | yes |
| Links and is created through the factory | yes | yes |
| Enumerates devices when none exist | yes (0 devices, no crash) | yes (0 devices, no crash) |
| `open()` with no device | clean error | clean error |
| Audible output / latency / underruns | **not tested** (no hardware) | **not tested** |

The `null` backend ran 10 s of audio with 64-frame buffers: 7500 callbacks, 0 deadline misses
(mean ~0.6 us, max ~90 us). That measures the generator and meter only, not any hardware path.

## API observations (not performance conclusions)
- PortAudio: C API, error codes, explicit `paOutputUnderflow` callback flag used for xrun counting,
  per-device suggested latency.
- RtAudio 5.x: C++ API, errors as exceptions (wrapped so none escape the backend). RtAudio 6 changed
  to error return codes, so the backend will need adapting when moving to 6.x.
- Both printed noise from JACK/Pulse/ALSA probing on a machine with no audio server; the application
  should not surface that as an error.

## Still required before choosing
1. Run `lvce_audio_probe` on real hardware on each target OS (Linux, Windows, macOS) with several buffer sizes.
2. Compare achievable latency and underrun behaviour under CPU load.
3. Check WASAPI/ASIO (Windows), CoreAudio (macOS), ALSA/PulseAudio/JACK (Linux) coverage.
4. Check packaging (vcpkg/Conan/system packages) and confirm each license for GPLv3 distribution.

```
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
./build/tools/lvce_audio_probe --list --backend portaudio
./build/tools/lvce_audio_probe --backend portaudio --seconds 5 --buffer 128
./build/tools/lvce_audio_probe --backend rtaudio   --seconds 5 --buffer 128
```
Results from real machines should be added to this file.
