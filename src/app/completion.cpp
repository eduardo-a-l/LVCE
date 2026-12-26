#include <lvce/app/completion.hpp>

#include <algorithm>

#include <lvce/lang/lexer.hpp>

namespace lvce::app {
namespace {

bool word_byte(char c) {
  const auto u = static_cast<unsigned char>(c);
  return u >= 0x80 || c == '_' || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
}

}  // namespace

Completion complete(std::string_view source, std::size_t cursor) {
  cursor = std::min(cursor, source.size());
  std::size_t start = cursor;
  while (start > 0 && word_byte(source[start - 1])) --start;

  Completion out;
  out.prefix = std::string(source.substr(start, cursor - start));
  out.annotation = start > 0 && source[start - 1] == '@';
  if (!out.prefix.empty() && out.prefix.front() >= '0' && out.prefix.front() <= '9') return out;

  const auto lexed = lang::lex(source, {.emit_comments = true});
  for (const auto& t : lexed.tokens) {
    const std::size_t from = t.span.offset;
    const std::size_t to = from + t.span.length;
    if (cursor <= from || cursor > to) continue;
    const std::string_view text = t.text(source);
    // A line comment or an unterminated string still holds a cursor at its very end.
    if (t.kind == lang::TokenKind::LineComment) return out;
    if (t.kind == lang::TokenKind::Error && text.starts_with('"')) return out;
    if ((t.kind == lang::TokenKind::BlockComment || t.kind == lang::TokenKind::StringLiteral) && cursor < to) return out;
    if (t.kind == lang::TokenKind::BlockComment && !text.ends_with("*/")) return out;
  }

  std::vector<std::string> all;
  if (out.annotation) {
    all = {"flags", "id", "pan", "velocity", "vibrato", "volume"};
  } else {
    all = {"break", "const", "continue", "else", "false", "fn",    "for",   "if",    "in",    "let",
           "meter", "note",  "part",     "pattern", "rest", "return", "section", "tempo", "track", "true", "voice", "while"};
    bool after_at = false;
    for (const auto& t : lexed.tokens) {
      // Not the word being typed, and not annotation names.
      if (t.kind == lang::TokenKind::Identifier && !after_at && t.span.offset != start) all.emplace_back(t.text(source));
      after_at = t.kind == lang::TokenKind::At;
    }
  }
  std::sort(all.begin(), all.end());
  all.erase(std::unique(all.begin(), all.end()), all.end());
  for (auto& word : all) {
    if (word.starts_with(out.prefix) && word != out.prefix) out.words.push_back(std::move(word));
  }
  return out;
}

}  // namespace lvce::app
