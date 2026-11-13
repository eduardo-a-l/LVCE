# Voicebank compatibility findings

Observations from real UTAU voicebanks used to drive the design of `lvce::voicebank`.
Voicebank files themselves are **never** committed: their licenses forbid redistribution
(spec section 20.3). The integration test reads a local copy through an environment variable.

## Kasane Teto, standalone library (`TETO-tandoku-100619.zip`)
Used for testing under its published non-commercial terms. Facts about the package:

| Aspect | Finding | Consequence for LVCE |
|---|---|---|
| Archive filenames | CP932, **no UTF-8 flag**; 325 of 326 entries also carry an Info-ZIP Unicode Path extra field (0x7075) | Archive extraction needs its own filename decoding: prefer the Unicode Path field, fall back to a configurable legacy codepage. Not implemented yet. |
| Text files | `oto.ini`, `character.txt` are CP932, CRLF, no BOM | Decoding is explicit and strict (`decode_to_utf8`); detection is a heuristic with user override. |
| Layout | No `oto.ini` in the root; two sub-bank folders each with their own `oto.ini`; `character.txt` in the library folder | Discovery is recursive; every `oto.ini` is a separate sub-bank. |
| Entries | 358 entries over 158 samples (319 + 39); one sample may carry several aliases with different timings | The model keeps entries, not one record per sample. |
| Duplicates / gaps | No duplicate aliases, no missing or unreferenced samples, no malformed lines | Baseline "clean bank"; other banks will need the diagnostics. |
| Numbers | All integer-valued, no negative cutoffs in this bank | Parser still accepts decimals and keeps negative cutoff as written. |
| Aliases | 7 aliases use full-width Latin (e.g. `ｘか`) distinct from half-width (`xか`) | Alias lookup is byte-exact; **no** NFKC/NFC normalization. |
| `character.txt` | Contains a Windows-style `sample=` path with a backslash | `normalize_path_separators` is applied before using it as a path. |
| Audio | 44.1 kHz, 16-bit, mono WAV, with `.frq` frequency-map files beside each | `.frq` handling is a later concern (resamplers may generate/use them). |

## Implementation status
- Strict CP932 and UTF-8 decoding. POSIX builds use `iconv`; Windows builds use `MultiByteToWideChar`
  (code path written but **not yet built or tested**, CI is Linux-only).
- `oto.ini` parser: preserves values exactly, records line numbers, reports malformed lines.
- Loader: recursive discovery, per-file encoding, sample resolution with a case-insensitive fallback
  (reported as a warning), alias index, diagnostics.
- `prefix.map` is implemented (parser, loader integration, `Voicebank::resolve`): tab-separated
  `note<TAB>prefix<TAB>suffix`, alias = prefix + lyric + suffix, root of the bank only, decoded
  like the other text files. Decisions: a repeated note keeps the last entry (warning); flat note
  names are rejected (UTAU names are sharps only); if the mapped alias does not exist,
  resolution falls back to the plain lyric and reports `fell_back`; the loader warns when an
  entry's prefix/suffix matches no alias. **Verified only on synthetic fixtures** (the Teto bank
  has no prefix.map); real banks may differ (e.g. per-sub-bank maps, other separators).
- Not yet implemented: archive (zip) reading, WAV header inspection, `.frq` handling.
