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
