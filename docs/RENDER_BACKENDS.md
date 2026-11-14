# Render backends (Phase 1 / 4 groundwork)

## What exists

- `render/process.hpp`: `run_process`, a blocking external-process runner (UTF-8 args, no shell,
  bounded stdout/stderr capture, timeout and `std::stop_token` cancellation that kill the whole
  process tree). Never call it from the audio callback.
- `render/backend.hpp`: the three roles as separate interfaces: `Resampler`, `Wavtool`,
  `IntegratedRenderer`, plus `RenderError` and `BackendCapabilities`. A backend may implement
  several roles; nothing assumes one process launch per note.
- `render/utau_cli.hpp`: the UTAU-style command-line contracts (resampler: 13 positional
  arguments; wavtool: output, input, stp, `length@tempo+/-overlap`, envelope), note-name and
  pitch-string helpers.
- `render/external_tools.hpp`: `ExternalResampler` / `ExternalWavtool`, adapters over `run_process`
  that detect failure, timeout, cancellation, and "success but no output".

## Verification status

**Resamplers: verified against two real tools** (`lvce_render_probe` on Windows, run by the
project owner, Kasane Teto standalone bank, alias "kana a", C4, 500 ms, no flags, ASCII input name):

| Tool | Exit | Time | Output | Measured pitch |
|---|---|---|---|---|
| moresampler 0.8.2 | 0 | 160 ms | 44.1 kHz mono 16-bit, 522.4 ms, peak 0.51 | 261.6 Hz (C4 = 261.6) |
| straycat-rs | 0 | 290 ms | 44.1 kHz mono 16-bit, 555.0 ms, peak 0.63 | 261.6 Hz |

So both accept: the 13 positional arguments in `utau_cli.hpp` order, `!120` for tempo, a pitch
string **without** run-length compression (`AAAA`), and an empty flags argument. Both write a
valid WAV at the requested pitch.

Findings that matter for the render pipeline:

- **Output is longer than requested** (+22 ms for moresampler, +55 ms for straycat-rs at a
  500 ms request). Render planning and the wavtool step must not assume exact length. The cause
  is not established here; trimming is presumably the wavtool's job (via `length@tempo` and
  overlap), which is NOT yet verified (see below).
- **moresampler analyzes the sample on first use** ("Data record is not detected. The required
  file will be generated in the current session.") and writes its analysis next to the input.
  Because the probe uses a throwaway work folder, that cost is paid on every probe run. The real
  render cache (Phase 4) should keep per-sample analysis data across renders, or first-note
  latency will be much worse than the 160 ms seen here.
- Both tools print progress to stdout and exit 0 on success; `run_process` captures this without
  problems.
- Windows paths were passed as native (backslash) paths and worked.

**Still not verified:**

- Wavtools: no real wavtool has been run yet (argument layout, `length@tempo+overlap` sign, and
  whether the tool writes the output WAV directly or UTAU's split `.whd` / `.dat` files).
- Non-ASCII input path (`--keep-bank-name`), resampler flags, a real pitch bend, and a negative
  cutoff (cutoff measured from the end of the sample).
- Any other resampler.

## Known limitations / open items

- Pitch strings are encoded without run-length compression (`#n#`); the decoder rejects it
  rather than guess its semantics. Long bends are therefore longer than necessary but valid.
- `IntegratedRenderRequest` is provisional and will be revisited after the Worldline
  investigation.
- Windows: pipe handles are inheritable, so a process launched concurrently from another thread
  could hold a pipe open and delay EOF by up to 200 ms (bounded by the drain grace period).
- No test yet that a grandchild process is killed with its parent.
- Fake wavtool ignores overlap and envelope; it only validates and records them.

## Checking a real resampler (`lvce_render_probe`)

The argument layout in `utau_cli.hpp` is documented-convention only, so it needs checking against
the tools people actually use. `lvce_render_probe` renders one note of an installed voicebank
through a real resampler and tells you what happened.

```
lvce_render_probe --resampler C:\path\to\resampler.exe --bank "C:\path\to\installed\bank"
                  [--alias TEXT] [--note C4] [--length 500] [--flags TEXT] [--timeout 30000]
                  [--work-dir FOLDER] [--keep-bank-name]
```

It prints the exact command line that was run, the exit code and stderr, the measured output
(sample rate, length, level, **measured pitch**), and a verdict. Exit status 0 = the tool behaved,
1 = problems found, 2 = setup/usage error. Resampler quirks it can reveal: wrong argument count or
order, non-zero exit, no output file, silent output, wrong length, pitch off or an octave out.

- The sample is **copied** to a private work folder first (as `input.wav`, plus its `_wav.frq`), so
  resamplers that write cache files next to their input never touch your voicebank. A clean pass
  deletes the folder; a failure keeps it and prints where.
- `--keep-bank-name` hands the resampler the sample's real (possibly non-ASCII) file name, to test
  whether the tool copes with Japanese paths.
- Alias selection follows `prefix.map` for the chosen note, like normal rendering.

The same logic runs as an opt-in test (skipped unless both variables are set; nothing is ever
uploaded or committed). PowerShell:

```
$env:LVCE_TEST_RESAMPLER = "C:\path\to\resampler.exe"
$env:LVCE_TEST_VOICEBANK_TETO = "C:\path\to\installed\bank"
$env:LVCE_TEST_RESAMPLER_FLAGS = ""          # optional
ctest --test-dir cmake-build-debug -R "Real resampler" --output-on-failure
```

It renders two scenarios (C4 flat, A3 with a pitch bend); on failure the message includes the full
command line, stderr and every problem.

## Pitch measurement

`render/wav.hpp` (`analyze_wav`) reads PCM 16/24/32-bit and float32 WAV (extensible included) and
estimates f0 by autocorrelation over the middle of the first channel, taking the first strong
peak so a strong second harmonic is not mistaken for the fundamental. Verified on synthetic tones
(80-880 Hz at 22.05/44.1/48 kHz, within 1%). It reports "no pitch" for silence, noise and very
short clips instead of guessing. It is a sanity check, not a production pitch tracker.

## Fixed along the way

`run_process` resolves a relative executable path against the *caller's* directory on POSIX (the
child may chdir before exec, which made `./tool` fail). Covered by a regression test.
