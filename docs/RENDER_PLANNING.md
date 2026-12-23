# Render planning (Phase 4)

Header: `lvce/render/plan.hpp`. Spec 6 and 13.

`plan_render(tempo_map, phoneme_events, voicebank, options)` turns one track's phoneme events into
`RenderSegment`s: one resampler job per phoneme, plus where to place it, how much of it to use,
how to fade it, and a cache key. It does no I/O except reading file size/mtime for fingerprints, and it
does not run anything: executing jobs, the cache store and mixing come later.

## Design decisions

- **LVCE mixes; no wavtool.** No real wavtool was available to verify (see RENDER_BACKENDS.md), and
  OpenUtau also mixes in-process, so each phoneme is rendered by the resampler alone and LVCE's
  audio layer places and crossfades the segments (spec 3.5).
- **Placement is separate from rendering.** The resampler's arguments and the cache key contain only
  what changes the produced audio. Moving a note, or changing a neighbour's overlap, changes
  placement but not the render, so cached audio stays valid.
- **Requested length is rounded up** to a granularity (default 50 ms). A real resampler returns more
  than requested anyway (+22/+55 ms measured), so `audible_s` says how much to use. Rounding keeps the
  request, and so the cache key, stable under small edits to neighbouring notes.
- **Time comes from the tempo map**, so tempo changes inside a note are handled; the resampler
  receives the tempo at the phoneme's onset.

## Geometry (oto model)

For a phoneme with onset `t0`, preutterance `P`, length `L`, and an adjacent next phoneme with
preutterance `Pn` and overlap `On`:

- the segment starts at `t0 - P`, so the sample's preutterance point lands on the beat. For the first
  note this is before time zero: `RenderPlan::pre_roll_s` says how far;
- it is audible for `P + L + (On - Pn)`; with no adjacent next phoneme, `P + L`;
- it fades in over its own overlap after another phoneme, and out over `On`. Consequently one segment
  ends exactly when the next one's fade-in finishes (a tested invariant);
- "adjacent" means the neighbouring phoneme starts no later than this one ends. A rest, an
  unresolved phoneme or a missing sample file breaks adjacency.

A **negative overlap** means no crossfade and a gap: the previous phoneme ends `|On|` ms before this
one starts, and short default fades (5 ms in, 10 ms out) are used. A negative **preutterance** is
treated as 0 (note diagnostic). A phoneme shorter than the next one's preutterance is kept audible
for a minimum of 10 ms (`render.masked-by-next`).

## Pitch curve

Every request carries a flat (0-cent) pitch curve spanning the requested length at UTAU's 96 points
per quarter note (`tempo * 96 / 60` points per second, plus two), capped at 8000 points. An empty curve
is NOT "no bend": straycat-rs panics on it (see RENDER_BACKENDS.md). A flat curve is keyed as
`flat/N` in the cache key.

## Cache key

`RenderKey::canonical` lists: format version, resampler identity/version, sample rate, sample file
name plus fingerprint (size and mtime of the wav and of its `_wav.frq`), alias, pitch, offset,
consonant, cutoff, requested length, tempo, velocity, volume, modulation, flags, pitch bend.
`hash` is a 64-bit FNV-1a used for file names; a cache must compare `canonical` on a hit so a
collision can never return the wrong audio. The sample's absolute path is deliberately not part of
the key, so moving a voicebank does not invalidate its renders.

## Real-bank findings (Kasane Teto "tandoku")

- 50 of 319 entries have `overlap = -10` (the k-row and similar): the gap idiom above. This is why
  negative overlap is kept rather than clamped.
- Preutterance median 40 ms, overlap median 21 ms; `- さ` has preutterance 112 ms, so the first note
  of a phrase needs about 0.11 s of pre-roll.
- An opt-in test (`LVCE_TEST_VOICEBANK_TETO`) compiles an LVCE song, phonemizes it and plans it
  against the real bank: every segment gets an existing sample file and plausible placement.

## What is NOT verified

Nothing here has been checked by ear or against audio: the tests prove the geometry is internally
consistent, not that it matches UTAU/OpenUtau output. Specifically unverified:
the reading of a negative overlap as a gap; fixed consonant velocity (100, no scaling of
preutterance/overlap); whether real resamplers honour the requested length when it is rounded;
sample-accurate alignment once rendered audio exists.

## Not done yet

- Executing jobs (queue, timeouts, cancellation, staging non-ASCII paths), the cache store, trimming
  to `audible_s`, mixing with the fades, and an end-to-end `.lvce` to WAV tool.
- Pitch bends/portamento (including the `+` continuation), expressions, velocity, flags per note.
- Dependencies between neighbouring renders for partial re-rendering (spec 6.5).
