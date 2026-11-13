# Native project format (version 1)

UTF-8 JSON, pretty-printed, deterministic output. API: `lvce/project/project_io.hpp`.

## Contents (v1)

`format` ("lvce-project"), `version`, `name`, `tempo`, `time_signatures`, `next_manual_serial`,
`tracks` -> `parts` -> `notes` (identity, provenance, start, duration, midi_note, lyric,
phonetic_hint) and `overrides` (target identity + changed fields).

Not in v1 because the model parts do not exist yet: source files, phonemization settings,
phoneme events, expression lanes, editor state. Caches and render output are never stored.

## Decisions

- **No JSON dependency.** A small strict reader/writer lives in `project/json.*`: exact int64,
  strict UTF-8 and `\u` handling, duplicate keys rejected, nesting depth capped, errors with
  line/column. A UTF-8 BOM and CRLF line endings are tolerated on read.
- **64-bit ids are decimal strings** (`node`, `next_manual_serial`) so they stay exact in any
  JSON consumer.
- **Versioning.** Files newer than the program fail with `UnsupportedVersion`. Older files go
  through a migration table (`run_migrations`); the table is empty at v1 and the mechanism is
  tested with stand-in migrations.
- **Unknown fields** in a same-version file load with a warning each and are **not preserved**
  on save; the caller must tell the user.
- **Model problems** (duplicate identities, invalid notes) load as diagnostics, not errors, so a
  damaged project can still be opened and repaired. Structural problems (missing fields, wrong
  types, invalid tempo/meter maps) are errors that name the field path, e.g.
  `tracks[0].parts[0].notes[2].midi_note: expected an integer`.
- **Saving** writes `<file>.tmp` then renames over the target; a failed save leaves the existing
  file intact.

## Not done yet

- Autosave and crash recovery (spec 16.1) build on `save_project` but are not implemented.
- Resource references for voicebanks beyond an id string (location, version fingerprint,
  reconnect workflow).
- Preserving unknown fields across a load/save cycle.
