#include <lvce/app/edit.hpp>

#include <numeric>

#include <lvce/core/model.hpp>
#include <lvce/core/note_name.hpp>
#include <lvce/lang/compile.hpp>
#include <lvce/lang/lexer.hpp>

namespace lvce::app {

std::expected<std::vector<Replacement>, std::string> edit_note(std::string_view source, const NoteChange& change) {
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

  // The statement: 'note' pitch duration [lyric] ';', possibly after annotations.
  using K = lang::TokenKind;
  const auto tokens = lang::lex(source).tokens;
  std::size_t at = 0;
  while (at < tokens.size() && (tokens[at].span.line < change.line ||
                                (tokens[at].span.line == change.line && tokens[at].span.column < change.column))) {
    ++at;
  }
  while (at < tokens.size() && tokens[at].kind != K::KwNote) ++at;
  const auto kind = [&](std::size_t i) { return i < tokens.size() ? tokens[i].kind : K::EndOfFile; };

  std::vector<Replacement> out;
  const std::size_t pitch = at + 1, length = at + 2;
  const bool fraction = kind(length) == K::IntLiteral && kind(length + 1) == K::Slash && kind(length + 2) == K::IntLiteral;
  const std::size_t after = length + (fraction ? 3 : 1);
  if (change.new_ticks != change.ticks) {
    const K next = kind(after);
    const bool ends = next == K::Semicolon || next == K::StringLiteral || next == K::Identifier || next == K::RBrace || next == K::EndOfFile;
    if (kind(length) != K::IntLiteral || !ends || change.new_ticks <= 0) {
      return std::unexpected("this note's length is computed; edit it in the code");
    }
    const std::int64_t whole = core::kTicksPerQuarter * 4;
    const std::int64_t by = std::gcd(change.new_ticks, whole);
    const auto& first = tokens[length].span;
    const auto& last = tokens[after - 1].span;
    out.push_back({first.offset, last.offset + last.length - first.offset,
                   std::to_string(change.new_ticks / by) + "/" + std::to_string(whole / by)});
  }
  if (change.new_midi != change.midi) {
    // The length must follow the literal directly: "C4 + 2" is computed.
    if (kind(pitch) != K::NoteLiteral || (kind(length) != K::IntLiteral && kind(length) != K::LParen)) {
      return std::unexpected("this note's pitch is computed; edit it in the code");
    }
    if (change.new_midi < 0 || change.new_midi > 127) return std::unexpected("that pitch is outside C-1 to G9");
    out.push_back({tokens[pitch].span.offset, tokens[pitch].span.length, core::note_name(change.new_midi)});
  }
  return out;
}

}  // namespace lvce::app
