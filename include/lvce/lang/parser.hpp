#pragma once
// Recursive-descent parser (spec 10.2). It decides syntax only; whether a program makes musical
// sense is semantic analysis. Like the lexer it never throws and always returns a tree: syntax
// errors become diagnostics plus ErrorExpr/ErrorStmt nodes, and parsing resynchronizes at the
// next statement so one typo does not hide the rest of the file.
#include <string_view>
#include <vector>

#include <lvce/lang/ast.hpp>
#include <lvce/lang/lexer.hpp>
#include <lvce/lang/source.hpp>

namespace lvce::lang {

struct ParseResult {
  Program program;
  // Lexer diagnostics first, then parser diagnostics, each in source order.
  std::vector<Diagnostic> diagnostics;

  [[nodiscard]] bool has_errors() const noexcept;
};

// Lexes and parses `source` (UTF-8).
[[nodiscard]] ParseResult parse(std::string_view source);
// Parses an existing lexer result; `lexed` must come from `source`.
[[nodiscard]] ParseResult parse(std::string_view source, const LexResult& lexed);

}  // namespace lvce::lang
