# Core model (Phase 2, part 1)

Headers: `lvce/core/time.hpp`, `lvce/core/model.hpp`. No dependency on UI, language or backends.

## Decisions

- **Time.** 480 ticks per quarter note. `Ticks`, `Seconds` and `Frames` are distinct types.
  Tempo is piecewise constant (no ramps yet). Bars and beats are 0-based internally.
  Acoustic onset (preutterance) and render deadlines are not part of this layer.
- **Event identity.** A structured key, never a position and never a hash: source syntax node +
  generation path (e.g. loop indices), or an explicit name, or a project-allocated manual
  identity (reserved `~` prefix). Compared structurally, so identities cannot collide.
- **Provenance.** Origin (authored / generated / materialized / manual), source location,
  generating construct, and for materialized events the identity they came from. The generation
  context itself lives in the identity.
- **Overrides.** Stored apart from the evaluated project, keyed by identity, applied to a copy.
  Orphaned, ambiguous or invalid overrides are reported and **not** applied.
- **Materialization.** Bakes the override into the note, removes it from the override set, gives
  the note a fresh manual identity and records the original identity. Refuses (changing nothing)
  for missing, ambiguous or non-generated events.

## Not done yet

- Phoneme events, expression lanes, render jobs.
- Serialization / native project format and migrations.
- Reconciling identities across *code edits* (needs the language layer: syntax-node identity
  must itself survive edits). Today identities are taken as given by the evaluator.
- Undo/redo for materialization (the spec allows undo history or project metadata; only the
  metadata route exists).
- Overrides apply only to notes; per-event overrides for phonemes/expressions follow with those.
