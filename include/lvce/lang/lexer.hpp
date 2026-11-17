#pragma once
// Lexer (spec 10.1). Never throws and never stops at the first problem: invalid input becomes
// an Error token plus a diagnostic, and lexing continues, so the editor keeps useful tokens
// while the user is mid-edit (live coding).
#include <string_view>
#include <vector>

#include <lvce/lang/source.hpp>
#include <lvce/lang/token.hpp>

namespace lvce::lang {

struct LexOptions {
  // Comments are trivia and normally dropped; syntax highlighting wants them.
  bool emit_comments = false;
};

struct LexResult {
  std::vector<Token> tokens;  // always ends with exactly one EndOfFile token
  std::vector<Diagnostic> diagnostics;

  [[nodiscard]] bool has_errors() const noexcept;
};

// `source` must be UTF-8. Invalid UTF-8 is reported, not rejected.
[[nodiscard]] LexResult lex(std::string_view source, const LexOptions& options = {});

}  // namespace lvce::lang
