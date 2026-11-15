#pragma once
// Source positions and diagnostics shared by every stage of the language pipeline.
//
// A Span is the canonical location: a byte range in the UTF-8 source text. Line and column are
// stored for convenience and refer to the START of the span. Columns count Unicode code points
// (not bytes, not UTF-16 units), so UI code that needs another unit converts from the offset.
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include <lvce/core/model.hpp>

namespace lvce::lang {

struct Span {
  std::uint32_t offset = 0;  // byte offset of the first byte
  std::uint32_t length = 0;  // length in bytes
  std::uint32_t line = 1;    // 1-based line of the first byte
  std::uint32_t column = 1;  // 1-based code-point column of the first byte

  [[nodiscard]] constexpr std::uint32_t end() const noexcept { return offset + length; }
  constexpr bool operator==(const Span&) const = default;
};

struct LineColumn {
  std::uint32_t line = 1;
  std::uint32_t column = 1;
  constexpr bool operator==(const LineColumn&) const = default;
};

// Resolves byte offsets to line/column. A line break is "\n", "\r\n" or a lone "\r".
// Keeps its own copy of the text, so it may outlive the string it was built from.
class LineIndex {
 public:
  explicit LineIndex(std::string_view source);
  // Offsets past the end are clamped to the end of the text.
  [[nodiscard]] LineColumn locate(std::uint32_t offset) const;
  [[nodiscard]] std::uint32_t line_count() const noexcept;

 private:
  std::string source_;
  std::vector<std::uint32_t> line_starts_;
};

// For the Musical Core's provenance. `file` is project-relative UTF-8.
[[nodiscard]] core::SourceLocation to_source_location(const Span& span, std::string file);

enum class Severity { Error, Warning, Note };

// `code` is a stable machine-readable id such as "lex.unterminated-string".
struct Diagnostic {
  Severity severity = Severity::Error;
  std::string code;
  std::string message;
  Span span;
};

}  // namespace lvce::lang
