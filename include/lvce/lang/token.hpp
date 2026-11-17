#pragma once
// Tokens of the LVCE language. See docs/LANGUAGE.md for the lexical grammar.
#include <cstdint>
#include <string>
#include <string_view>
#include <variant>

#include <lvce/lang/source.hpp>

namespace lvce::lang {

// X(Name, display text)
#define LVCE_TOKEN_KINDS(X)                                                             \
  X(EndOfFile, "end of file")                                                           \
  X(Error, "invalid token")                                                             \
  X(LineComment, "line comment")                                                        \
  X(BlockComment, "block comment")                                                      \
  X(Identifier, "identifier")                                                           \
  X(IntLiteral, "integer literal")                                                      \
  X(FloatLiteral, "float literal")                                                      \
  X(StringLiteral, "string literal")                                                    \
  X(NoteLiteral, "note literal")                                                        \
  /* keywords (the last four groups are reserved for planned features) */               \
  X(KwLet, "'let'") X(KwConst, "'const'") X(KwFn, "'fn'") X(KwPattern, "'pattern'")     \
  X(KwTrack, "'track'") X(KwPart, "'part'") X(KwSection, "'section'")                   \
  X(KwTempo, "'tempo'") X(KwMeter, "'meter'") X(KwNote, "'note'") X(KwRest, "'rest'")   \
  X(KwIf, "'if'") X(KwElse, "'else'") X(KwFor, "'for'") X(KwIn, "'in'")                 \
  X(KwWhile, "'while'") X(KwReturn, "'return'") X(KwBreak, "'break'")                   \
  X(KwContinue, "'continue'") X(KwTrue, "'true'") X(KwFalse, "'false'")                 \
  X(KwMatch, "'match'") X(KwEnum, "'enum'") X(KwModule, "'module'") X(KwUse, "'use'")   \
  X(KwType, "'type'")                                                                   \
  /* operators and punctuation */                                                       \
  X(Plus, "'+'") X(Minus, "'-'") X(Star, "'*'") X(Slash, "'/'") X(Percent, "'%'")       \
  X(StarStar, "'**'") X(Eq, "'='") X(EqEq, "'=='") X(BangEq, "'!='") X(Lt, "'<'")       \
  X(LtEq, "'<='") X(Gt, "'>'") X(GtEq, "'>='") X(AmpAmp, "'&&'") X(PipePipe, "'||'")    \
  X(Bang, "'!'") X(PlusEq, "'+='") X(MinusEq, "'-='") X(StarEq, "'*='")                 \
  X(SlashEq, "'/='") X(PercentEq, "'%='") X(Arrow, "'->'") X(FatArrow, "'=>'")          \
  X(Dot, "'.'") X(DotDot, "'..'") X(DotDotEq, "'..='") X(Comma, "','")                  \
  X(Semicolon, "';'") X(Colon, "':'") X(ColonColon, "'::'") X(LParen, "'('")            \
  X(RParen, "')'") X(LBrace, "'{'") X(RBrace, "'}'") X(LBracket, "'['")                 \
  X(RBracket, "']'") X(Pipe, "'|'") X(Tilde, "'~'") X(At, "'@'")

enum class TokenKind : std::uint8_t {
#define X(name, text) name,
  LVCE_TOKEN_KINDS(X)
#undef X
};

// Human-readable name for diagnostics, e.g. "'let'" or "identifier".
[[nodiscard]] std::string_view to_string(TokenKind kind) noexcept;
[[nodiscard]] bool is_keyword(TokenKind kind) noexcept;
[[nodiscard]] bool is_comment(TokenKind kind) noexcept;

// IntLiteral -> int64_t, FloatLiteral -> double, NoteLiteral -> int64_t (MIDI note number),
// StringLiteral -> decoded string (escapes resolved). Everything else carries no value.
using TokenValue = std::variant<std::monostate, std::int64_t, double, std::string>;

struct Token {
  TokenKind kind = TokenKind::EndOfFile;
  Span span;
  TokenValue value;

  // The exact source text of the token. `source` must be the text that was lexed.
  [[nodiscard]] std::string_view text(std::string_view source) const noexcept {
    return source.substr(span.offset, span.length);
  }
};

}  // namespace lvce::lang
