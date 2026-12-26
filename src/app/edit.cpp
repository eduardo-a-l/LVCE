#include <lvce/app/edit.hpp>

#include <algorithm>
#include <numeric>

#include <lvce/core/model.hpp>
#include <lvce/core/note_name.hpp>
#include <lvce/lang/compile.hpp>
#include <lvce/lang/lexer.hpp>

namespace lvce::app {

namespace {

using K = lang::TokenKind;

// Where an editable note is written.
struct Written {
  std::vector<lang::Token> tokens;
  std::size_t first = 0;    // the statement's first token
  std::size_t keyword = 0;  // 'note'
  std::size_t after = 0;    // the token after a literal length
  bool fraction = false;    // the length is n/d
  [[nodiscard]] K kind(std::size_t i) const { return i < tokens.size() ? tokens[i].kind : K::EndOfFile; }
  // The length is a literal that nothing is computed from.
  [[nodiscard]] bool plain_length() const {
    const K next = kind(after);
    return kind(keyword + 2) == K::IntLiteral &&
           (next == K::Semicolon || next == K::StringLiteral || next == K::Identifier || next == K::RBrace || next == K::EndOfFile);
  }
};

std::expected<Written, std::string> find_note(std::string_view source, const NoteChange& change) {
  const auto song = lang::compile(source);
  if (song.has_errors()) return std::unexpected("fix the errors in the code first");

  const core::Note* note = nullptr;
  std::size_t sung = 0;
  for (const auto& track : song.project.tracks) {
    for (const auto& part : track.parts) {
      for (const auto& n : part.notes) {
        if (n.provenance.location.line != change.line || n.provenance.location.column != change.column) continue;
        note = &n;
        ++sung;
      }
    }
  }
  const std::string stale = "the code has changed since the piano roll was drawn; apply it first";
  if (!note) return std::unexpected(stale);
  if (sung != 1 || note->provenance.origin != core::Provenance::Origin::Authored) {
    return std::unexpected("this note comes from a loop, function or pattern; edit the code that makes it");
  }
  if (note->midi_note != change.midi || note->duration.value != change.ticks) return std::unexpected(stale);

  // The statement: annotations, then 'note' pitch duration [lyric] ';'.
  auto tokens = lang::lex(source).tokens;
  std::size_t at = 0;
  while (at < tokens.size() && (tokens[at].span.line < change.line ||
                                (tokens[at].span.line == change.line && tokens[at].span.column < change.column))) {
    ++at;
  }
  Written w{std::move(tokens), at, at};
  while (w.keyword < w.tokens.size() && w.tokens[w.keyword].kind != K::KwNote) ++w.keyword;
  if (w.keyword >= w.tokens.size()) return std::unexpected(stale);
  const std::size_t length = w.keyword + 2;
  w.fraction = w.kind(length) == K::IntLiteral && w.kind(length + 1) == K::Slash && w.kind(length + 2) == K::IntLiteral;
  w.after = length + (w.fraction ? 3 : 1);
  return w;
}

std::string length_text(std::int64_t ticks) {
  const std::int64_t whole = core::kTicksPerQuarter * 4;
  const std::int64_t by = std::gcd(ticks, whole);
  return std::to_string(ticks / by) + "/" + std::to_string(whole / by);
}

// A lyric as a string literal.
std::string string_literal(std::string_view lyric) {
  std::string out = "\"";
  for (const char c : lyric) {
    if (static_cast<unsigned char>(c) < 0x20) continue;
    if (c == '"' || c == '\\') out += '\\';
    out += c;
  }
  return out + '"';
}

}  // namespace

std::expected<std::vector<Replacement>, std::string> edit_note(std::string_view source, const NoteChange& change) {
  const auto found = find_note(source, change);
  if (!found) return std::unexpected(found.error());
  const Written& w = *found;
  const std::size_t pitch = w.keyword + 1, length = w.keyword + 2, after = w.after;

  std::vector<Replacement> out;
  if (change.new_ticks != change.ticks) {
    if (!w.plain_length() || change.new_ticks <= 0) {
      return std::unexpected("this note's length is computed; edit it in the code");
    }
    const auto& first = w.tokens[length].span;
    const auto& last = w.tokens[after - 1].span;
    out.push_back({first.offset, last.offset + last.length - first.offset, length_text(change.new_ticks)});
  }
  if (change.new_midi != change.midi) {
    // The length must follow the literal directly: "C4 + 2" is computed.
    if (w.kind(pitch) != K::NoteLiteral || (w.kind(length) != K::IntLiteral && w.kind(length) != K::LParen)) {
      return std::unexpected("this note's pitch is computed; edit it in the code");
    }
    if (change.new_midi < 0 || change.new_midi > 127) return std::unexpected("that pitch is outside C-1 to G9");
    out.push_back({w.tokens[pitch].span.offset, w.tokens[pitch].span.length, core::note_name(change.new_midi)});
  }
  return out;
}


std::expected<std::vector<Replacement>, std::string> act_on_note(std::string_view source, const NoteChange& change, NoteAction action,
                                                                 std::string_view lyric) {
  const auto found = find_note(source, change);
  if (!found) return std::unexpected(found.error());
  const Written& w = *found;

  std::size_t semicolon = w.after;
  while (semicolon < w.tokens.size() && w.kind(semicolon) != K::Semicolon) ++semicolon;
  if (semicolon >= w.tokens.size()) return std::unexpected("cannot tell where this note ends; edit it in the code");
  const std::size_t from = w.tokens[w.first].span.offset;
  const std::size_t to = w.tokens[semicolon].span.offset + 1;
  const std::string computed = "this note's length or lyric is computed; edit it in the code";
  if (!w.plain_length()) return std::unexpected(computed);
  const std::size_t length_from = w.tokens[w.keyword + 2].span.offset;
  const std::size_t length_to = w.tokens[w.after - 1].span.offset + w.tokens[w.after - 1].span.length;

  std::vector<Replacement> out;
  switch (action) {
    case NoteAction::Lyric: {
      const std::string quoted = string_literal(lyric);
      if (w.kind(w.after) == K::Semicolon) {
        out.push_back({length_to, 0, " " + quoted});
      } else if (w.kind(w.after) == K::StringLiteral && w.kind(w.after + 1) == K::Semicolon) {
        out.push_back({w.tokens[w.after].span.offset, w.tokens[w.after].span.length, quoted});
      } else {
        return std::unexpected(computed);
      }
      break;
    }
    case NoteAction::Split: {
      if (change.ticks < 2 || change.ticks % 2 != 0) return std::unexpected("this note is too short to split");
      const std::string half = std::string(source.substr(from, length_from - from)) + length_text(change.ticks / 2) +
                               std::string(source.substr(length_to, to - length_to));
      // The second goes on a line of its own if the first has one.
      std::size_t line = from;
      while (line > 0 && source[line - 1] != '\n') --line;
      const std::string_view indent = source.substr(line, from - line);
      const bool alone = indent.find_first_not_of(" \t") == std::string_view::npos;
      out.push_back({from, to - from, half + (alone ? "\n" + std::string(indent) : " ") + half});
      break;
    }
    case NoteAction::Rest: out.push_back({from, to - from, "rest " + length_text(change.ticks) + ";"}); break;
    case NoteAction::Remove: {
      std::size_t begin = from, end = to;
      while (begin > 0 && (source[begin - 1] == ' ' || source[begin - 1] == '\t')) --begin;
      // A line with nothing else on it goes altogether.
      if ((begin == 0 || source[begin - 1] == '\n') && end < source.size() && source[end] == '\n') ++end;
      else begin = from;
      out.push_back({begin, end - begin, ""});
      break;
    }
  }

  std::string result(source);
  for (const auto& r : out) result.replace(r.offset, r.length, r.text);
  if (lang::compile(result).has_errors()) return std::unexpected("that would break the code (a repeated @id?); edit it by hand");
  return out;
}

std::expected<std::vector<Replacement>, std::string> add_note(std::string_view source, const NoteChange& after, std::int64_t gap,
                                                              std::int64_t length, int midi, std::string_view lyric) {
  const auto found = find_note(source, after);
  if (!found) return std::unexpected(found.error());
  const Written& w = *found;
  if (gap < 0 || length <= 0 || midi < 0 || midi > 127) return std::unexpected("a note cannot be added there");

  std::size_t semicolon = w.keyword;
  while (semicolon < w.tokens.size() && w.kind(semicolon) != K::Semicolon) ++semicolon;
  if (semicolon >= w.tokens.size()) return std::unexpected("cannot tell where that note ends; edit the code");
  const std::size_t next = semicolon + 1;

  // Is a rest with a literal length written next?
  std::int64_t rest = 0;
  std::size_t rest_end = 0;
  if (w.kind(next) == K::KwRest && w.kind(next + 1) == K::IntLiteral) {
    const bool fraction = w.kind(next + 2) == K::Slash && w.kind(next + 3) == K::IntLiteral;
    const std::size_t end = next + (fraction ? 4 : 2);
    if (w.kind(end) == K::Semicolon) {
      const auto number = [&](std::size_t i) { return std::get<std::int64_t>(w.tokens[i].value); };
      rest = number(next + 1) * core::kTicksPerQuarter * 4 / (fraction ? number(next + 3) : 1);
      rest_end = w.tokens[end].span.offset + 1;
    }
  }
  const bool last = w.kind(next) == K::RBrace || w.kind(next) == K::EndOfFile;
  if (gap > 0 && !last && gap >= rest) {
    return std::unexpected("add notes in the rest right after a note, or after the last one");
  }

  // Lay the new statements out as the note before them is.
  const std::size_t from = w.tokens[w.first].span.offset;
  std::size_t line = from;
  while (line > 0 && source[line - 1] != '\n') --line;
  const std::string_view indent = source.substr(line, from - line);
  const std::string between = indent.find_first_not_of(" \t") == std::string_view::npos ? "\n" + std::string(indent) : " ";

  if (rest > 0 && gap < rest) length = std::min(length, rest - gap);
  std::string added;
  const auto say = [&](const std::string& statement) { added += (added.empty() ? "" : between) + statement; };
  if (gap > 0) say("rest " + length_text(gap) + ";");
  say("note " + core::note_name(midi) + " " + length_text(length) + " " + string_literal(lyric) + ";");
  if (rest > gap + length) say("rest " + length_text(rest - gap - length) + ";");

  std::vector<Replacement> out;
  if (rest > 0 && gap < rest) {
    const std::size_t start = w.tokens[next].span.offset;
    out.push_back({start, rest_end - start, added});
  } else {
    out.push_back({w.tokens[semicolon].span.offset + 1, 0, between + added});
  }
  std::string result(source);
  result.replace(out[0].offset, out[0].length, out[0].text);
  if (lang::compile(result).has_errors()) return std::unexpected("that would break the code; edit it by hand");
  return out;
}

}  // namespace lvce::app
