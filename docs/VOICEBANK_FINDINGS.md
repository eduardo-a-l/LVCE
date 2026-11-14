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
- **Archive reading** is implemented (`voicebank/zip.hpp`, `inflate.hpp`): ZIP central directory,
  stored and deflate entries via an in-house RFC 1951 decoder (no zlib), CRC-32 verification,
  bounded reads, overlap and local/central mismatch detection. Not supported, and reported as
  errors: ZIP64, multi-disk, encryption, other compression methods.
  - Names are decoded per entry: Info-ZIP Unicode Path field (validated against the stored
    name's CRC) > UTF-8 flag > archive-wide detection (UTF-8 if every legacy name is valid UTF-8,
    else CP932) or a caller override. Backslashes are converted only *after* decoding because
    0x5C is a legal CP932 trail byte. Names that cannot be decoded are %XX-escaped, marked
    undecodable, and never guessed. `names_ambiguous()` flags names valid under both encodings
    (e.g. `C3 A9` is "e-acute" in UTF-8 and two half-width katakana in CP932), so a UI can ask.
  - `make_preview` inspects without extracting: counts, `oto.ini` / `character.txt` /
    `prefix.map` locations, common root folder, and unsafe entries (absolute paths, `..`,
    drive letters / `:`, control characters, Windows device names, symlinks).
  - **Verified on the real Teto archive** (opt-in `LVCE_TEST_VOICEBANK_ZIP`): 326 entries, every
    file decodes and matches its CRC (13.2 MB), 325 names come from the Unicode field and the
    CP932 reading of the raw bytes equals the Unicode path for all 325. The UTF-8-flag and
    detection paths, and hostile archives, are covered by synthetic fixtures only.
- **Installation** is implemented (`voicebank/install.hpp`): `plan_install` validates the whole
  archive without touching disk; `install_zip` extracts into a sibling temporary folder and moves
  it into place only after every file is written and CRC-verified, so failure or cancellation
  leaves nothing behind. Policy: unsafe paths (zip-slip, `..`, absolute, drive/`:`, device names),
  undecodable names, encrypted/unsupported entries, duplicate or case-colliding names, file/folder
  conflicts and limit violations (entries, per-file and total size) refuse the *whole* archive;
  symlinks are skipped with a warning; an existing non-empty destination is refused and there is no
  overwrite option; a single common root folder is stripped by default.
  **Verified end to end on the real Teto archive:** all 323 files extract byte-identical to the
  archive's copies and the installed bank loads through `load_voicebank` (358 entries, no errors).
  Everything else (hostile archives, rollback, cancellation, Unicode names) is synthetic.
  Known limit: on Windows, paths over 255 characters are rejected with a clear error (no `\\?\`
  long-path support yet).
- Not yet implemented: WAV header inspection, `.frq` handling.

## Installing from the command line (`lvce_install`)

```
lvce_install ARCHIVE.zip DESTINATION_FOLDER [--names auto|utf8|cp932] [--keep-root] [--preview]
```

Prints a preview (counts, size, `oto.ini` / `character.txt` / `prefix.map`, how file names were
read, any unsafe entries, and both readings of ambiguous names), then installs with progress.
`--preview` installs nothing. The destination must not exist yet (or be empty); on any refusal or
failure nothing is left behind. Exit status 0 ok, 1 refused/failed, 2 usage error.
It is a thin front end over `plan_install` / `install_zip`; the policy is described above.
