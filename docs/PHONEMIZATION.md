# Phonemization (Phase 3)

Headers: `lvce/phonemizer/phonemizer.hpp`, `kana.hpp`. Spec 3.3 and 12.

## Model

A `Phonemizer` turns a monophonic line of notes (`NoteInput`, with ABSOLUTE start times) into
`PhonemeEvent`s that resolve against a `voicebank::Voicebank`. It never throws: problems are
`PhonemeDiagnostic`s, and a phoneme that cannot be resolved is still returned (empty `alias`) so
the Phoneme Editor can show it.

- **Derived, not saved.** Phoneme events are recomputed from the notes and the bank; they are not
  part of the project file. The user's manual correction is the note's `phonetic_hint`, which
  overrides the lyric without destroying it (spec 12.3). An empty hint means silence.
- **Identity.** An event is keyed by `(note identity, index)`, so later phoneme-level overrides have
  a stable target.
- **Time.** `start`/`duration` are the *nominal musical span*. Acoustic onset (preutterance,
  overlap) and scheduling deadlines are render planning's job (spec 13), not computed here.
- **Resolution.** `alias` is the exact oto alias (prefix.map applied) and `entry` its `AliasRef`
  (the first, if sub-banks share the alias); it is valid only while the voicebank is alive.
- `collect_notes(track)` flattens parts into absolute-time inputs; `make_phonemizer("ja-cv")`.

## `ja-cv`: Japanese consonant-vowel (kana) banks

1. The lyric is first tried **as one alias exactly as written**, so romaji banks (`ka`) work.
2. Otherwise it is split into morae (romaji is converted to kana first; a small kana joins the
   kana before it, so `きゃ` is one mora). A multi-mora lyric shares the note's duration equally,
   the last one absorbing the remainder. If the note is shorter than its syllables in ticks, only
   what fits is kept.
3. Candidate aliases, best first. After silence: `- x`, then `x`. Legato: `x`. Each in the spelling
   as written, then hiragana, then katakana. "After silence" means no sounding note reaches this
   note's onset (a rest, a gap, or an empty-lyric note).
4. `ー` repeats the previous phoneme's vowel (`か` + `ー` gives `あ`); `+` holds the previous
   phoneme at the new note (a `continuation` event with the same alias; pitch handling between the
   two is render planning's concern).
5. A missing alias gives `phonemizer.alias-not-found` listing every candidate tried. A prefix.map
   alias that does not exist but whose plain alias does gives the note-level
   `phonemizer.prefix-map-fallback`.

Romaji (`kana::romaji_to_kana`): Hepburn and Kunrei spellings, `n`/`nn`/`n'` for ん, doubled
consonants (`kka`) and `tch` for っ.

### VCV banks

A connected note asks for `a か` (the vowel before it, or `n` after ん) first, then `か`, then `- か`
rather than silence. In such a bank `+` sings on with `a あ` instead of repeating the consonant. A
preutterance too long for a short previous note is shortened as UTAU does (see the render planner).
CVVC banks are sung with their CV entries only.

### っ (sokuon)

A closure, heard as silence; the next syllable is a phrase start (`- x` preferred).

- Inside a lyric (`gakkou`) it is silent for its equal share of the note.
- Opening a lyric (`kko`) it takes no time from its own note: the previous sound ends a 16th note
  early (at most half of it), so the syllable stays on the beat.
- Alone on a note it is silent like a rest.
- If the bank has an alias for it, that alias is sung like any other mora.

How this sounds on a real bank has **not** been checked by listening.

### Real-bank check (Kasane Teto, "tandoku")

Its `oto.ini` is a plain kana CV bank: `か`, a phrase-start variant `- か`, katakana aliases
(`カ`, `- カ`) pointing at the same samples, and a few `* x` aliases whose purpose is not known and
which are never selected. With the opt-in test (`LVCE_TEST_VOICEBANK_TETO` set to the installed
folder) all 100 basic, voiced and contracted syllables resolve, both as phrase starts and
legato, and romaji `kya`, `きゃ` and `キャ` give the same alias. Rendering with these aliases has
**not** been verified.

## Not done yet

- ヴ/ゔ edge cases beyond what the bank lists.
- CVVC transitions, ARPAbet/English banks, dictionary-based pronunciation, other languages.
- Phoneme-level manual edits (timing, per-phoneme alias choice); only the note-level hint exists.
- Selecting a phonemizer per voicebank from `character.txt`/config; for now it is explicit.
- Multi-pitch behaviour of `+` (portamento) and the unknown `* x` aliases.
