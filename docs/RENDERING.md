# Rendering: execution, cache, mixing and `lvce_render`

Headers: `lvce/render/{audio_io,tone_resampler,mixer,cache,executor,render_project}.hpp`.
Planning (what to render, where it goes) is in RENDER_PLANNING.md; this is everything that turns a plan
into audio. None of it runs in the audio callback (spec 6.3, 14).

## Pipeline

`render_project(project, bank, resampler, cache, options)`:
1. per track: `collect_notes` -> phonemize -> `plan_render` (tempo map, oto geometry, cache keys);
2. `execute_plan`: for each unique `RenderKey`, take the audio from the cache or run the resampler;
3. `mix` all tracks into one buffer (sample-accurate placement, trimming to the audible length,
   linear fades, clipping report).

Output has the project's pre-roll before time zero (`pre_roll_s`): the first consonant starts before
the first beat, so time zero is that far into the buffer.

## Executor (`execute_plan`)

- A worker pool (default `min(4, hardware threads)`); identical keys are rendered once and share one
  buffer; a failure only affects its own segment (the rest of the song still renders).
- **Jobs that read the same sample file never run at the same time**, because moresampler writes its
  analysis next to its input; different samples run in parallel.
- Cancellation (`std::stop_token`) stops new jobs and is passed to the resampler (a running
  external process is killed with its process tree).
- Resampler output goes to `<cache>/work/`, is decoded, stored in the cache and deleted.
- `Resampler::resample` must be callable concurrently (the in-process tone backend and
  `ExternalResampler` both are).

## Cache (`RenderCache`)

Memory LRU in front of a directory. Each entry is `<hash>.wav` (32-bit float) plus `<hash>.key`
holding the full canonical key text.
- A hit requires the full key text to match, so a hash collision can never give wrong audio.
- Writes are atomic (temp file + rename); an entry counts only when both files exist and decode.
- Float storage means a cached segment is **bit-identical** to a fresh render of 16/24-bit output
  (verified: a re-run writes a byte-identical WAV).
- The disk limit evicts the least recently used entries (a hit refreshes the file's time);
  `max_disk_bytes = 0` makes it memory-only. Deleting the folder loses nothing but time.
- Moving a note, or changing a neighbour's overlap, does not invalidate a render (the key holds only
  what changes the audio); changing pitch, length, tempo, sample, flags, the resampler or the sample
  rate does.

## Mixer

Placement by `round((start_s + pre_roll) * rate)`; each segment trimmed to `audible_s` (resamplers
return more than requested); fades are linear and complementary, so a crossfade between two steady
signals stays steady (tested). Sources at another rate or channel count are converted (linear
interpolation; adequate here, not a mastering-grade resampler). Clipping is reported, never hidden:
the file is clamped only when written.

## `ToneResampler`

A built-in backend (`--resampler tone`) that renders a sine at the requested pitch instead of voice
samples. It makes the whole pipeline checkable without any UTAU tool: the tests measure the pitch of
each note in the mixed audio (C4/E4/G4 within 4 Hz) and the silence of a rest. It also lets you hear
the rhythm and the crossfades. **It is not a voice.**

## Pitch glides

Two notes that touch glide into each other: a cosine curve of `portamento_ms` (default 80,
`--portamento`) centred on the boundary, at most half of either note. Each segment's pitch string is
read from one line for the whole phrase, so the two sides of a crossfade agree. There is no glide
across a rest or between overlapping notes, and no per-note glide control yet. Vibrato (`@vibrato`, see
LANGUAGE.md) is added to the same pitch line. A glide makes a
segment depend on its neighbour's pitch, so changing one note can re-render the notes next to it.

## `lvce_render`

`--play` plays the result on the default output (PortAudio, else RtAudio); `--out` is then optional.
`--loop` repeats it until Ctrl+C. Rendering finishes before playback starts.

`--watch` (implies `--play`) checks the song file about five times a second. After a save it compiles
and renders while the old audio keeps playing, then fades over to the new one at the same musical
time. Only changed segments are rendered; the rest come from the cache. A version that does not
compile, or has a segment that fails to render, is reported and not played. The voicebank is not
reloaded. Saves made while rendering are picked up afterwards.

`lvce::audio::Player` does the playback: play, pause, stop, seek, loop and replacing the buffer while
playing. `process()` runs on the audio thread and never blocks, allocates or frees; a replaced buffer
is released by the control thread once no callback can still be reading it. Play, pause and seek are
faded; loop wraps and buffer replacement are not yet, so they can click. There is no transport in
musical time and no scheduler yet.

```
lvce_render SONG.lvce --bank VOICEBANK_FOLDER --out SONG.wav [--resampler PATH|tone] [options]
```
Compile errors are printed as `file:line:column: error: message [code]` and nothing is rendered.
Exit codes: 0 ok; 1 usage, compile or load error; 2 rendered but incomplete (a segment failed, or
Ctrl-C). Options are listed at the top of `tools/render/main.cpp` (`--cache`, `--stage-dir`, `--jobs`,
`--timeout`, `--track`, `--sample-rate`, `--channels`, `--gain-db`, `--format`, `--flags`,
`--trim-pre-roll`, `--clear-cache`).

### Trying it on Windows with a real resampler

```
build-probe\tools\lvce_render.exe song.lvce ^
  --bank C:\Users\EDUARDO\Documents\Voicebanks\TETO\重音テト音声ライブラリー ^
  --resampler C:\Users\EDUARDO\Documents\OpenUtau\OpenUtau-win-x64\Resamplers\straycat-rs.exe ^
  --stage-dir C:\lvce-stage --out song.wav
```
First run `--resampler tone` on the same song to confirm timing and pitch, then the real resampler;
compare by ear. Use `--stage-dir` with an ASCII path: moresampler cannot open non-ASCII sample paths
(verified), and the Teto folders are Japanese. The cache identity of an external tool is its file name,
size and modification time (its version cannot be queried), so replacing the executable invalidates
its renders; `--resampler-id` overrides it.

## What is verified and what is not

Verified: WAV decoding/encoding (including malformed input), the cache (collisions, damage, eviction,
concurrency; ThreadSanitizer clean), the executor (dedup, failure isolation, cancellation, per-sample
serialization), mixing arithmetic, the end-to-end timeline with the tone backend, the CLI including
non-ASCII paths and an external-process backend (the repo's fake resampler, with staging).

**Not verified: anything involving a real resampler's audio.** Whether the oto geometry
(preutterance/overlap/negative overlap), the requested-length rounding and the sample alignment sound
right with moresampler or straycat-rs is unknown until someone listens. The tone backend proves the
timeline is placed as planned, not that the voice samples line up on the beat.

## Not done yet

Pitch curves and portamento, flags and expressions per note, velocity, in-process rendering
(Worldline), partial re-rendering driven by edits (the cache already makes unchanged segments free),
streaming playback while rendering, a voicebank registry to pick a bank per track.
