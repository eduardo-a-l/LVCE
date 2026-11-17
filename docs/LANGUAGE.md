# LVCE language (Phase 5)

Headers: `lvce/lang/source.hpp`, `token.hpp`, `lexer.hpp`, `ast.hpp`, `parser.hpp`, `sema.hpp`. The language layer
depends only on `core`; it knows nothing about Qt, voicebanks or synthesis (spec 8.2).

The spec leaves the exact grammar open (22.2). This document records the decisions taken so far.
The lexer, the parser and semantic analysis exist; evaluation into the Musical Core comes next.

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

## Syntax (parser)

```
program     := statement*
statement   := annotation* ( let | assign | expr ';' | note | rest | tempo | meter | container
                           | fn | if | for | while | return | break | continue | block | ';' )
annotation  := '@' IDENT [ '(' [ expr (',' expr)* [','] ] ')' ]
let         := ('let' | 'const') IDENT [ ':' type ] '=' expr ';'
assign      := target ('=' | '+=' | '-=' | '*=' | '/=' | '%=') expr ';'     target: name, a[i], a.b
note        := 'note' expr expr [ expr ] ';'                               pitch duration [lyric]
rest        := 'rest' expr ';'
tempo       := 'tempo' expr ';'          meter := 'meter' expr ';'
container   := ('track' | 'part' | 'section') IDENT block
fn          := ('fn' | 'pattern') IDENT '(' [ param (',' param)* [','] ] ')' [ '->' type ] block
param       := IDENT [ ':' type ]
if          := 'if' expr block [ 'else' ( if | block ) ]
for         := 'for' IDENT 'in' expr block          while := 'while' expr block
return      := 'return' [ expr ] ';'                block := '{' statement* '}'
type        := IDENT ('::' IDENT)* | '[' type ']'
```

Expressions, lowest to highest precedence (all left-associative unless noted):
`a..b` / `a..=b` (not chainable), `||`, `&&`, `== !=`, `< <= > >=`, `+ -`, `* / %`, unary `- !`,
`**` (right-associative; `-2 ** 2` is `-(2 ** 2)`), then postfix call `f(x)`, index `a[i]`, field
`a.b`. Primaries: literals, `true`/`false`, names (`a` or `a::b`), `( expr )`, `[ a, b ]`.

- Statements are validated for *placement* (a `track` inside a `fn`, a `note` outside a part) by
  semantic analysis, not by the parser.
- Rhythm values are ordinary expressions: `1/4` is the division `1 / 4`; semantic analysis
  gives integer fractions their musical meaning.
- **Known ambiguity:** `note x (1/4);` reads `x (1/4)` as the call `x(1/4)`. Only names, calls,
  indexing and field access can be called or indexed, so `note C4 (1/4);` is fine; write
  `note (x) (1/4);` or use a literal when the pitch is a variable.
- `note` is both a statement keyword and a type name (`let p: note = C4;`).
- `note C4 -1/4;` is the subtraction `C4 - 1/4`; write `note C4 (-1/4);` (a negative duration is
  rejected by semantic analysis anyway).
- Annotations go *before* a statement. `@id("name")` is the explicit event identity of spec 5.2.

## Error recovery

One diagnostic per broken statement (the first is the useful one), `ErrorExpr`/`ErrorStmt` nodes in
the tree, and resynchronization at the next `;`, the end of a skipped `{...}` group, an enclosing
`}`, or a statement keyword, so a typo does not hide the rest of the file. A token right after a
lexer error does not produce a second diagnostic. Nesting deeper than 128 levels stops the parse
with `parse.too-deeply-nested` instead of overflowing the stack. An unclosed `{` adds a `Note`
diagnostic pointing at the opening brace.

## AST

`ast.hpp`. Each node carries a `NodeId` (`core::SyntaxNodeId`) and a `Span`. Ids are unique within
a parse and deterministic for a given text, but they are not stable across edits (inserting a
statement shifts the later ids); stable identity across edits is future work, and explicit
`@id` annotations are the supported route today. `dump()` prints a compact S-expression of a tree,
used by the tests.

## Semantic analysis

`sema.hpp`: `analyze(program)` returns diagnostics plus `SemanticInfo` (the type of every
expression, and which declaration each name refers to, for navigation and for evaluation).

**Types:** `int`, `float`, `ratio`, `bool`, `string`, `note`, lists `[T]`, and `range` (only
for `for`). `ratio` is an exact rational: `1/4` is a ratio, never `0` or `0.25`, so rhythms stay
exact (`1/4 + 1/4 + 1/2` is exactly `1`). Conversions: `int -> ratio -> float`. `int / int`
is a `ratio`; `%` needs ints (or floats). An int raised to a negative power is rejected.
`note + int` and `int + note` are notes, `note - int` is a note, `note - note` is an `int`
(semitones). Strings concatenate with `+`. There is no other implicit conversion: a `note`
position accepts an int MIDI number, but `let x: note = 60;` is an error.

**Names:** block scopes; shadowing an outer name is allowed, redeclaring in the same scope is
not; no use before declaration. `fn` and `pattern` are hoisted within the program, so they can
be called before they appear and can call each other. Near-miss names get a "did you mean"
hint. `const` initializers must be built from literals, other constants and operators.
Parameters, loop variables and constants cannot be assigned. Builtins: `voice(string)`,
`len(list or string)`.

**Functions:** parameters must have a type annotation (inference is planned). A `fn` without
`-> type` returns nothing; a `fn` with one must return on every path. A `pattern` emits events
and returns nothing. A call that returns nothing has no value (`let x = f();` is an error).

**Placement:**

| Statement | Allowed in |
|---|---|
| `track` | the top level (also inside top-level `if`/`for`) |
| `section`, `part` | a track or section |
| `note`, `rest` | a part or a pattern (including inside `if`/`for`/`while` there) |
| calling a pattern | a part or another pattern |
| `tempo`, `meter` | top level, track, section, part (not in `fn`/`pattern`) |
| `fn`, `pattern` declarations | the top level only |
| `let`, `const`, assignment, control flow | anywhere |
| `return` | `fn`/`pattern` bodies; `break`/`continue` inside loops |

Sibling track/section/part names must be unique.

**Musical validation** (when the value is known at analysis time, using exact constant folding
with overflow checks): a duration must be a positive `int` or `ratio` (floats are rejected: use
`1/4`, not `0.25`); a pitch must be 0..127; tempo must be in (0, 1000]; division by zero is an
error. `meter` is read literally as `numerator/denominator` with integer literals (numerator
1..64, denominator a power of two up to 64), because `4/4` and `2/2` fold to the same ratio but
are different meters. Values that depend on variables are checked later, during evaluation.

**Annotations:** only `@id("name")` is known (others warn). It must have one non-empty string
that does not start with `~` (reserved for manual events, spec 5.2) and must be unique in the
program; it applies to notes, rests, calls, loops and containers. Inside a loop or pattern the
same statement runs several times, so every event would share the id: that is a warning.

**Warnings:** unreachable code (once per block), expression statements with no effect,
unknown annotations, ids in repeated code.

## Not done yet

- Evaluation into the Musical Core (expanding loops and patterns, provenance, event identity),
  and checks of values only known at evaluation time (pitch of a loop variable, etc.).
- Type inference for parameters and return types, generics, modules and qualified names.
- Phonetic-hint syntax; per-track properties such as the voicebank (for now `voice("...")`).
- Tempo/meter changes at a position, `match`, enums (keywords are reserved).
- Reconciling node identity across edits (needs a tree-diff against the previous parse).
- Source > 4 GiB is refused (spans use 32-bit offsets).
