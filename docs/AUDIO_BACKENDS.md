# Audio backend evaluation (Phase 1)

Status: **in progress. PortAudio is provisionally preferred; no final decision.** This document
records what has been verified and what still needs real hardware.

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

## Results from real machines
### Windows (MSYS2 UCRT64 GCC, PortAudio 19.7, built in CLion)
- Enumeration works: 10 output devices exposed across four Windows host APIs (MME, DirectSound, WASAPI,
  WDM-KS). The same physical output appears once per host API.
- MME device names are truncated (~31 characters), a limitation of that API.
- Names are UTF-8; a non-UTF-8 console shows accents garbled (display only).
- WASAPI devices reported 48000 Hz default; MME/DirectSound/WDM-KS reported 44100 Hz. Pass `--rate` to match.
- Design consequences: group devices by host API; persist host API + device name rather than a raw index
  (indices change when devices appear or disappear); let the user pick the API (WASAPI vs others).
- Playback/latency numbers: pending (see below).

Suggested runs (Windows; match `--rate` to the device). Select by API and name, not by index, because
indices shift when devices are connected (this happened during testing: connecting headphones moved
every index, so an index copied from an earlier listing silently pointed at a different device):
```
lvce_audio_probe --backend portaudio --api WASAPI --name headphones --rate 48000 --seconds 5 --buffer 128
lvce_audio_probe --backend portaudio --api DirectSound --rate 44100 --seconds 5 --buffer 256
lvce_audio_probe --backend portaudio --api MME --rate 44100 --seconds 5 --buffer 256
```
Measured so far (Windows, PortAudio 19.7):
- MME, 44100 Hz, buffer 256: audible; 0 xruns, 0 deadline misses; driver-reported latency ~104 ms.
- DirectSound, 48000 Hz, buffer 128: ran with 0 xruns and 0 deadline misses; driver-reported latency 120 ms.
- WASAPI, 48000 Hz, shared mode, selected by `--api WASAPI --name <headphones>` (all audible, 5 s each):

| Buffer (frames) | Reported latency | Xruns | Deadline misses | Mean / max callback |
|---|---|---|---|---|
| 64 | 22 ms | 0 | 0 | 0.7 us / 17 us |
| 128 | 22 ms | 0 | 0 | 1.4 us / 30 us |
| 256 | 22 ms | 0 | 0 | 2.8 us / 42 us |

  The reported latency does not change with the buffer size because the probe requests the device's
  default low-latency setting from PortAudio; the buffer size only sets the callback period.
  The callback only renders a sine wave, so its timings say nothing about real synthesis load.

## Provisional conclusion (not final)
- **PortAudio is the preferred backend for now.** On Windows it enumerates all host APIs, runs with no
  xruns, and WASAPI reports ~22 ms against ~104-120 ms for MME/DirectSound. Default to WASAPI on Windows.
- LVCE prepares audio ahead of playback, so output latency mainly affects transport responsiveness rather
  than note timing; ~22 ms is acceptable for that purpose.
- **RtAudio is not evaluated on Windows** (the MSYS2 package version is unclear and the backend targets
  RtAudio 5.x). It stays available behind the same interface.
- **Limits of the evidence:** one Windows machine, one sine tone, no CPU-load test, no measured (acoustic)
  latency, no WASAPI exclusive mode, no Linux or macOS hardware. Re-test on those before treating this as final.
Note: `reported_output_latency_ms` is what the driver claims, not an acoustic measurement; `max_us` and
`deadline_misses` describe our callback's execution time, not output delay.
