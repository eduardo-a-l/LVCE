# LVCE language (Phase 5)

Headers: `lvce/lang/source.hpp`, `lvce/lang/token.hpp`, `lvce/lang/lexer.hpp`. The language layer
depends only on `core`; it knows nothing about Qt, voicebanks or synthesis (spec 8.2).

The spec leaves the exact grammar open (22.2). This document records the decisions taken so far.
Only the **lexical** structure exists; the parser, AST and semantics come next.

## Source text and positions

- Source is UTF-8. Invalid UTF-8 is reported (`lex.invalid-utf8`), never rejected outright.
- A `Span` is the canonical location: byte `offset` and `length`. Each token and diagnostic
  also stores the `line` and `column` of its first byte.
- Lines are 1-based. A line break is `\n`, `\r\n` or a lone `\r`.
- Columns are 1-based and count **Unicode code points** (not bytes, not UTF-16 units). UI code
  that needs another unit converts from the byte offset. `LineIndex` resolves any offset.
- `to_source_location()` converts a span to the Musical Core's `SourceLocation` for provenance.

## Lexical grammar

- **Whitespace:** space, tab, `\n`, `\r`, `\v`, `\f`, and the Unicode space characters
  (U+0085, U+00A0, U+1680, U+2000-200A, U+2028/9, U+202F, U+205F, U+3000, U+FEFF/BOM).
  Newlines are not significant; statements are terminated with `;`.
- **Comments:** `// to end of line` and `/* block, nesting allowed */`. Dropped unless
  `LexOptions::emit_comments` is set (syntax highlighting).
- **Identifiers:** `[A-Za-z_]` or any non-space non-ASCII code point, then the same plus digits.
  Japanese and other lyrics-language names are therefore valid identifiers.
- **Keywords:** `let const fn pattern track part section tempo meter note rest if else for in
  while return break continue true false`. Reserved for planned features (spec 3.1):
  `match enum module use type`. Keywords are case-sensitive whole words.
- **Integers:** decimal, `_` allowed between digits (`1_000`), range of `int64`. No hex or
  negative literals (`-` is an operator). A letter glued to a number (`4th`, `0x10`) is an error.
- **Floats:** `1.5`, `2.5e-3`, `1e6`. A dot belongs to the number only if a digit follows, so
  `1..5` is `1`, `..`, `5` and `1.foo` is `1`, `.`, `foo`.
- **Strings:** `"..."`, one line. Escapes: `\n \r \t \0 \\ \" \u{1-6 hex}`. The token value is
  the decoded text; the token span covers the raw source.
- **Note literals:** `C4`, `C#4`, `C-1` ... `G9` (MIDI 0..127), sharps only, exactly the
  spelling `core::note_name()` prints. The token value is the MIDI number. Anything else
  (`C4x`, `C10`, `Db4`, `C04`, `C-0`) is an ordinary identifier, so a variable named `C4`
  is impossible but `Db4` or `C10` are fine. A sharp-shaped name that is not a note (`E#4`,
  `G#9`) is an error rather than a silent identifier.
- **Operators and punctuation** (longest match):
  `+ - * / % ** = == != < <= > >= && || ! += -= *= /= %= -> => . .. ..= , ; : :: ( ) { } [ ] | ~ @`.
  Rhythm values such as `1/4` are `Int Slash Int`; the parser decides what they mean.

## Error handling

The lexer never throws and never stops. Each problem yields a `Diagnostic` with a stable code
(`lex.unterminated-string`, `lex.invalid-note`, ...) and, where a token was being read, an
`Error` token, so the editor keeps useful tokens while the user is mid-edit. The token stream
always ends with exactly one `EndOfFile`.

## Not done yet

- Parser, AST (with persistent node ids, spec 10.3), semantic analysis, type checking,
  evaluation to Musical IR, and the real grammar/type system.
- Phonetic-hint syntax and the `@id(...)` explicit-identity annotation are only lexed (`@`).
- Source > 4 GiB is refused (spans use 32-bit offsets).
