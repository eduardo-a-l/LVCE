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

Everything above is verified **only against LVCE's own fake tools** (`tests/helpers/fake_*`),
which follow the contract as documented. That proves the plumbing, not compatibility.

Not yet verified against real tools:

- argument layout and number formatting accepted by real resamplers/wavtools (moresampler,
  straycat-rs, others), including flag handling and exit-code conventions;
- the `length@tempo+overlap` sign/format for wavtools;
- whether real tools tolerate non-ASCII paths on Windows.

These need opt-in tests on a machine that has the tools. Their licenses are unchecked and they
must not be uploaded or committed.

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
