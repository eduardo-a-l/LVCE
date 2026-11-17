#include <lvce/lang/lexer.hpp>

#include <array>
#include <charconv>
#include <cctype>
#include <cstdio>
#include <limits>
#include <string>

#include <lvce/core/note_name.hpp>

namespace lvce::lang {

std::string_view to_string(TokenKind kind) noexcept {
  switch (kind) {
#define X(name, text) \
  case TokenKind::name: return text;
    LVCE_TOKEN_KINDS(X)
#undef X
  }
  return "?";
}

bool is_keyword(TokenKind kind) noexcept { return kind >= TokenKind::KwLet && kind <= TokenKind::KwType; }
bool is_comment(TokenKind kind) noexcept { return kind == TokenKind::LineComment || kind == TokenKind::BlockComment; }

bool LexResult::has_errors() const noexcept {
  for (const auto& d : diagnostics) {
    if (d.severity == Severity::Error) return true;
  }
  return false;
}

namespace {

struct KeywordEntry {
  std::string_view text;
  TokenKind kind;
};
constexpr std::array<KeywordEntry, 26> kKeywords{{
    {"let", TokenKind::KwLet},         {"const", TokenKind::KwConst},   {"fn", TokenKind::KwFn},
    {"pattern", TokenKind::KwPattern}, {"track", TokenKind::KwTrack},   {"part", TokenKind::KwPart},
    {"section", TokenKind::KwSection}, {"tempo", TokenKind::KwTempo},   {"meter", TokenKind::KwMeter},
    {"note", TokenKind::KwNote},       {"rest", TokenKind::KwRest},     {"if", TokenKind::KwIf},
    {"else", TokenKind::KwElse},       {"for", TokenKind::KwFor},       {"in", TokenKind::KwIn},
    {"while", TokenKind::KwWhile},     {"return", TokenKind::KwReturn}, {"break", TokenKind::KwBreak},
    {"continue", TokenKind::KwContinue}, {"true", TokenKind::KwTrue},   {"false", TokenKind::KwFalse},
    {"match", TokenKind::KwMatch},     {"enum", TokenKind::KwEnum},     {"module", TokenKind::KwModule},
    {"use", TokenKind::KwUse},         {"type", TokenKind::KwType},
}};

struct Decoded {
  char32_t cp = 0;
  std::size_t length = 1;
  bool valid = false;
};

// Strict UTF-8 decoding: rejects overlong forms, surrogates and values above U+10FFFF.
Decoded decode(std::string_view s, std::size_t i) noexcept {
  const auto b0 = static_cast<std::uint32_t>(static_cast<unsigned char>(s[i]));
  if (b0 < 0x80U) return {static_cast<char32_t>(b0), 1, true};
  auto cont = [&](std::size_t k) -> std::int32_t {
    if (i + k >= s.size()) return -1;
    const auto b = static_cast<std::uint32_t>(static_cast<unsigned char>(s[i + k]));
    return (b & 0xC0U) == 0x80U ? static_cast<std::int32_t>(b & 0x3FU) : -1;
  };
  if (b0 >= 0xC2U && b0 <= 0xDFU) {
    const auto c1 = cont(1);
    if (c1 < 0) return {};
    return {static_cast<char32_t>(((b0 & 0x1FU) << 6) | static_cast<std::uint32_t>(c1)), 2, true};
  }
  if (b0 >= 0xE0U && b0 <= 0xEFU) {
    const auto c1 = cont(1);
    const auto c2 = cont(2);
    if (c1 < 0 || c2 < 0) return {};
    const std::uint32_t cp =
        ((b0 & 0x0FU) << 12) | (static_cast<std::uint32_t>(c1) << 6) | static_cast<std::uint32_t>(c2);
    if (cp < 0x800U || (cp >= 0xD800U && cp <= 0xDFFFU)) return {};
    return {static_cast<char32_t>(cp), 3, true};
  }
  if (b0 >= 0xF0U && b0 <= 0xF4U) {
    const auto c1 = cont(1);
    const auto c2 = cont(2);
    const auto c3 = cont(3);
    if (c1 < 0 || c2 < 0 || c3 < 0) return {};
    const std::uint32_t cp = ((b0 & 0x07U) << 18) | (static_cast<std::uint32_t>(c1) << 12) |
                             (static_cast<std::uint32_t>(c2) << 6) | static_cast<std::uint32_t>(c3);
    if (cp < 0x10000U || cp > 0x10FFFFU) return {};
    return {static_cast<char32_t>(cp), 4, true};
  }
  return {};
}

bool is_unicode_space(char32_t cp) noexcept {
  return cp == 0x85 || cp == 0xA0 || cp == 0x1680 || (cp >= 0x2000 && cp <= 0x200A) || cp == 0x2028 ||
         cp == 0x2029 || cp == 0x202F || cp == 0x205F || cp == 0x3000 || cp == 0xFEFF;
}

void append_utf8(std::string& out, char32_t cp) {
  const auto v = static_cast<std::uint32_t>(cp);
  if (v < 0x80U) {
    out.push_back(static_cast<char>(v));
  } else if (v < 0x800U) {
    out.push_back(static_cast<char>(0xC0U | (v >> 6)));
    out.push_back(static_cast<char>(0x80U | (v & 0x3FU)));
  } else if (v < 0x10000U) {
    out.push_back(static_cast<char>(0xE0U | (v >> 12)));
    out.push_back(static_cast<char>(0x80U | ((v >> 6) & 0x3FU)));
    out.push_back(static_cast<char>(0x80U | (v & 0x3FU)));
  } else {
    out.push_back(static_cast<char>(0xF0U | (v >> 18)));
    out.push_back(static_cast<char>(0x80U | ((v >> 12) & 0x3FU)));
    out.push_back(static_cast<char>(0x80U | ((v >> 6) & 0x3FU)));
    out.push_back(static_cast<char>(0x80U | (v & 0x3FU)));
  }
}

constexpr bool is_digit(int c) noexcept { return c >= '0' && c <= '9'; }
constexpr bool is_ascii_ident_start(int c) noexcept {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}

std::string hex(std::uint32_t v, int width) {
  char buf[16];
  std::snprintf(buf, sizeof buf, "%0*X", width, static_cast<unsigned>(v));
  return buf;
}

class Lexer {
 public:
  Lexer(std::string_view src, const LexOptions& options) : src_(src), options_(options) {}

  LexResult run() {
    if (src_.size() > std::numeric_limits<std::uint32_t>::max()) {
      diag("lex.source-too-large", "source is larger than 4 GiB", Span{});
      emit(TokenKind::EndOfFile, here());
      return std::move(result_);
    }
    while (pos_ < src_.size()) step();
    emit(TokenKind::EndOfFile, here());
    return std::move(result_);
  }

 private:
  std::string_view src_;
  LexOptions options_;
  std::size_t pos_ = 0;
  std::uint32_t line_ = 1;
  std::uint32_t column_ = 1;
  LexResult result_;

  // -- cursor ---------------------------------------------------------------------------------

  [[nodiscard]] int peek(std::size_t k = 0) const noexcept {
    return pos_ + k < src_.size() ? static_cast<unsigned char>(src_[pos_ + k]) : -1;
  }

  [[nodiscard]] Span here() const noexcept {
    return Span{static_cast<std::uint32_t>(pos_), 0, line_, column_};
  }

  // Every byte is consumed through here so line/column bookkeeping stays in one place.
  void advance(std::size_t n = 1) noexcept {
    for (; n > 0 && pos_ < src_.size(); --n) {
      const char c = src_[pos_];
      if (c == '\n') {
        ++line_;
        column_ = 1;
      } else if (c == '\r') {
        if (!(pos_ + 1 < src_.size() && src_[pos_ + 1] == '\n')) {
          ++line_;
          column_ = 1;
        }
      } else if ((static_cast<unsigned char>(c) & 0xC0U) != 0x80U) {
        ++column_;
      }
      ++pos_;
    }
  }

  [[nodiscard]] Span since(Span begin) const noexcept {
    begin.length = static_cast<std::uint32_t>(pos_) - begin.offset;
    return begin;
  }

  void emit(TokenKind kind, Span begin) { result_.tokens.push_back(Token{kind, since(begin), {}}); }

  // Valued tokens: the value is emplaced after the push. (Moving a TokenValue into the Token
  // inside push_back trips a GCC 14 -O3 -Wmaybe-uninitialized false positive.)
  template <class T>
  void emit(TokenKind kind, Span begin, T value) {
    emit(kind, begin);
    result_.tokens.back().value.template emplace<T>(std::move(value));
  }

  void diag(std::string code, std::string message, Span span, Severity sev = Severity::Error) {
    result_.diagnostics.push_back(Diagnostic{sev, std::move(code), std::move(message), span});
  }

  // Length in bytes of the identifier character at `i`, or 0 if there is none.
  [[nodiscard]] std::size_t ident_char_len(std::size_t i, bool allow_digit) const noexcept {
    if (i >= src_.size()) return 0;
    const int c = static_cast<unsigned char>(src_[i]);
    if (is_ascii_ident_start(c) || (allow_digit && is_digit(c))) return 1;
    if (c < 0x80) return 0;
    const Decoded d = decode(src_, i);
    return d.valid && !is_unicode_space(d.cp) ? d.length : 0;
  }

  // -- dispatch -------------------------------------------------------------------------------

  void step() {
    const int c = peek();
    const Span begin = here();
    if (c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\v' || c == '\f') {
      advance();
    } else if (c == '/' && peek(1) == '/') {
      line_comment(begin);
    } else if (c == '/' && peek(1) == '*') {
      block_comment(begin);
    } else if (is_digit(c)) {
      number(begin);
    } else if (c == '"') {
      string(begin);
    } else if (c >= 0x80) {
      const Decoded d = decode(src_, pos_);
      if (!d.valid) {
        invalid_utf8(begin);
      } else if (is_unicode_space(d.cp)) {
        advance(d.length);
      } else {
        identifier(begin);
      }
    } else if (is_ascii_ident_start(c)) {
      identifier(begin);
    } else {
      punctuation(begin);
    }
  }

  void invalid_utf8(Span begin) {
    while (pos_ < src_.size() && !decode(src_, pos_).valid) advance();
    diag("lex.invalid-utf8", "invalid UTF-8 byte sequence in source", since(begin));
    emit(TokenKind::Error, begin);
  }

  // -- comments -------------------------------------------------------------------------------

  void line_comment(Span begin) {
    while (pos_ < src_.size() && peek() != '\n' && peek() != '\r') advance();
    if (options_.emit_comments) emit(TokenKind::LineComment, begin);
  }

  void block_comment(Span begin) {
    advance(2);
    int depth = 1;  // block comments nest
    while (pos_ < src_.size() && depth > 0) {
      if (peek() == '/' && peek(1) == '*') {
        ++depth;
        advance(2);
      } else if (peek() == '*' && peek(1) == '/') {
        --depth;
        advance(2);
      } else {
        advance();
      }
    }
    if (depth > 0) diag("lex.unterminated-comment", "unterminated block comment", since(begin));
    if (options_.emit_comments) emit(TokenKind::BlockComment, begin);
  }

  // -- identifiers, keywords, note literals ---------------------------------------------------

  // A note literal is [A-G] ['#'] ['-'] digits, in the form core::note_name() produces.
  // Returns true if the text at the cursor is shaped like one (whether or not it is valid).
  bool try_note(Span begin) {
    const int first = peek();
    if (first < 'A' || first > 'G') return false;
    std::size_t k = 1;
    const bool sharp = peek(k) == '#';
    if (sharp) ++k;
    if (peek(k) == '-') ++k;
    const std::size_t digits_at = k;
    while (is_digit(peek(k))) ++k;
    if (k == digits_at) return false;
    if (ident_char_len(pos_ + k, true) != 0) return false;  // "C4x" is an ordinary identifier
    const std::string_view text = src_.substr(pos_, k);
    // parse_note_name() is lenient (it accepts "E#4" and "C-0"); literals must be canonical, i.e.
    // exactly what note_name() would print for the note.
    auto midi = core::parse_note_name(text);
    if (midi && core::note_name(*midi) != text) midi.reset();
    if (!midi) {
      if (!sharp) return false;  // "C10" is not a note: let it be an identifier
      advance(k);
      diag("lex.invalid-note", "'" + std::string(text) + "' is not a valid note name (sharps only, C-1..G9)",
           since(begin));
      emit(TokenKind::Error, begin);
      return true;
    }
    advance(k);
    emit(TokenKind::NoteLiteral, begin, static_cast<std::int64_t>(*midi));
    return true;
  }

  void identifier(Span begin) {
    if (try_note(begin)) return;
    while (const std::size_t n = ident_char_len(pos_, true)) advance(n);
    const std::string_view text = src_.substr(begin.offset, pos_ - begin.offset);
    for (const auto& kw : kKeywords) {
      if (kw.text == text) {
        emit(kw.kind, begin);
        return;
      }
    }
    emit(TokenKind::Identifier, begin);
  }

  // -- numbers --------------------------------------------------------------------------------

  void number(Span begin) {
    std::string digits;
    bool is_float = false;
    // Digits with single '_' separators between digits ("1_000").
    auto scan_digits = [&] {
      for (;;) {
        const int c = peek();
        if (is_digit(c)) {
          digits.push_back(static_cast<char>(c));
          advance();
        } else if (c == '_' && !digits.empty() && is_digit(static_cast<unsigned char>(digits.back())) &&
                   is_digit(peek(1))) {
          advance();
        } else {
          break;
        }
      }
    };
    scan_digits();
    if (peek() == '.' && is_digit(peek(1))) {  // "1..5" and "1.foo" are not floats
      digits.push_back('.');
      advance();
      scan_digits();
      is_float = true;
    }
    if (peek() == 'e' || peek() == 'E') {
      const std::size_t sign = (peek(1) == '+' || peek(1) == '-') ? 1 : 0;
      if (is_digit(peek(1 + sign))) {
        digits.push_back('e');
        advance();
        if (sign) {
          digits.push_back(static_cast<char>(peek()));
          advance();
        }
        scan_digits();
        is_float = true;
      }
    }
    if (ident_char_len(pos_, true) != 0) {  // "4th", "0x10", "1e"
      const Span suffix_begin = here();
      while (const std::size_t n = ident_char_len(pos_, true)) advance(n);
      diag("lex.invalid-number-suffix",
           "unexpected '" + std::string(src_.substr(suffix_begin.offset, pos_ - suffix_begin.offset)) +
               "' after number",
           since(begin));
      emit(TokenKind::Error, begin);
      return;
    }
    const char* first = digits.data();
    const char* last = digits.data() + digits.size();
    if (is_float) {
      double v = 0;
      const auto r = std::from_chars(first, last, v);
      if (r.ec != std::errc{} || r.ptr != last) {
        diag("lex.float-out-of-range", "float literal is out of range", since(begin));
        emit(TokenKind::Error, begin);
        return;
      }
      emit(TokenKind::FloatLiteral, begin, v);
    } else {
      std::int64_t v = 0;
      const auto r = std::from_chars(first, last, v);
      if (r.ec != std::errc{} || r.ptr != last) {
        diag("lex.integer-out-of-range", "integer literal is too large", since(begin));
        emit(TokenKind::Error, begin);
        return;
      }
      emit(TokenKind::IntLiteral, begin, v);
    }
  }

  // -- strings --------------------------------------------------------------------------------

  void escape(std::string& out) {
    const Span begin = here();
    advance();  // backslash
    const int c = peek();
    switch (c) {
      case 'n': out.push_back('\n'); advance(); return;
      case 'r': out.push_back('\r'); advance(); return;
      case 't': out.push_back('\t'); advance(); return;
      case '0': out.push_back('\0'); advance(); return;
      case '\\': out.push_back('\\'); advance(); return;
      case '"': out.push_back('"'); advance(); return;
      case 'u': {
        advance();
        if (peek() == '{') {
          advance();
          std::uint32_t v = 0;
          int count = 0;
          while (std::isxdigit(peek()) != 0 && count < 7) {
            const int h = peek();
            v = v * 16U + static_cast<std::uint32_t>(h <= '9' ? h - '0' : (h | 0x20) - 'a' + 10);
            ++count;
            advance();
          }
          if (peek() == '}' && count >= 1 && count <= 6 && v <= 0x10FFFFU && !(v >= 0xD800U && v <= 0xDFFFU)) {
            advance();
            append_utf8(out, static_cast<char32_t>(v));
            return;
          }
          if (peek() == '}') advance();
        }
        diag("lex.invalid-escape", "invalid \\u{...} escape (expected 1-6 hex digits of a Unicode scalar value)",
             since(begin));
        return;
      }
      default:
        if (c >= 0 && c != '\n' && c != '\r') {
          const Decoded d = decode(src_, pos_);
          advance(d.valid ? d.length : 1);
        }
        diag("lex.invalid-escape", "unknown escape sequence in string", since(begin));
        return;
    }
  }

  void string(Span begin) {
    advance();  // opening quote
    std::string value;
    bool terminated = false;
    while (pos_ < src_.size()) {
      const int c = peek();
      if (c == '"') {
        advance();
        terminated = true;
        break;
      }
      if (c == '\n' || c == '\r') break;  // strings do not span lines
      if (c == '\\') {
        escape(value);
      } else if (c < 0x80) {
        if (c < 0x20 && c != '\t') {
          const Span at = here();
          advance();
          diag("lex.control-character", "control character U+" + hex(static_cast<std::uint32_t>(c), 4) + " in string",
               since(at));
        } else {
          value.push_back(static_cast<char>(c));
          advance();
        }
      } else {
        const Decoded d = decode(src_, pos_);
        if (d.valid) {
          value.append(src_.substr(pos_, d.length));
          advance(d.length);
        } else {
          const Span at = here();
          advance();
          diag("lex.invalid-utf8", "invalid UTF-8 byte in string", since(at));
          append_utf8(value, U'\uFFFD');
        }
      }
    }
    if (!terminated) {
      diag("lex.unterminated-string", "unterminated string literal", since(begin));
      emit(TokenKind::Error, begin);
      return;
    }
    emit(TokenKind::StringLiteral, begin, std::move(value));
  }

  // -- operators and punctuation --------------------------------------------------------------

  void punctuation(Span begin) {
    const int c = peek();
    const int n = peek(1);
    auto tok = [&](TokenKind kind, std::size_t len) {
      advance(len);
      emit(kind, begin);
    };
    switch (c) {
      case '+': return n == '=' ? tok(TokenKind::PlusEq, 2) : tok(TokenKind::Plus, 1);
      case '-':
        if (n == '=') return tok(TokenKind::MinusEq, 2);
        return n == '>' ? tok(TokenKind::Arrow, 2) : tok(TokenKind::Minus, 1);
      case '*':
        if (n == '*') return tok(TokenKind::StarStar, 2);
        return n == '=' ? tok(TokenKind::StarEq, 2) : tok(TokenKind::Star, 1);
      case '/': return n == '=' ? tok(TokenKind::SlashEq, 2) : tok(TokenKind::Slash, 1);
      case '%': return n == '=' ? tok(TokenKind::PercentEq, 2) : tok(TokenKind::Percent, 1);
      case '=':
        if (n == '=') return tok(TokenKind::EqEq, 2);
        return n == '>' ? tok(TokenKind::FatArrow, 2) : tok(TokenKind::Eq, 1);
      case '!': return n == '=' ? tok(TokenKind::BangEq, 2) : tok(TokenKind::Bang, 1);
      case '<': return n == '=' ? tok(TokenKind::LtEq, 2) : tok(TokenKind::Lt, 1);
      case '>': return n == '=' ? tok(TokenKind::GtEq, 2) : tok(TokenKind::Gt, 1);
      case '|': return n == '|' ? tok(TokenKind::PipePipe, 2) : tok(TokenKind::Pipe, 1);
      case '.':
        if (n == '.') return peek(2) == '=' ? tok(TokenKind::DotDotEq, 3) : tok(TokenKind::DotDot, 2);
        return tok(TokenKind::Dot, 1);
      case ':': return n == ':' ? tok(TokenKind::ColonColon, 2) : tok(TokenKind::Colon, 1);
      case '&':
        if (n == '&') return tok(TokenKind::AmpAmp, 2);
        break;
      case ',': return tok(TokenKind::Comma, 1);
      case ';': return tok(TokenKind::Semicolon, 1);
      case '(': return tok(TokenKind::LParen, 1);
      case ')': return tok(TokenKind::RParen, 1);
      case '{': return tok(TokenKind::LBrace, 1);
      case '}': return tok(TokenKind::RBrace, 1);
      case '[': return tok(TokenKind::LBracket, 1);
      case ']': return tok(TokenKind::RBracket, 1);
      case '~': return tok(TokenKind::Tilde, 1);
      case '@': return tok(TokenKind::At, 1);
      default: break;
    }
    advance();
    const std::string shown = (c >= 0x20 && c < 0x7F) ? "'" + std::string(1, static_cast<char>(c)) + "'"
                                                       : "U+" + hex(static_cast<std::uint32_t>(c), 4);
    diag("lex.unexpected-character", "unexpected character " + shown, since(begin));
    emit(TokenKind::Error, begin);
  }
};

}  // namespace

LexResult lex(std::string_view source, const LexOptions& options) { return Lexer(source, options).run(); }

}  // namespace lvce::lang
