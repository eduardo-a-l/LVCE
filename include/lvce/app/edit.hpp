#pragma once
// Changes to a note made outside the text editor (dragging in the piano roll), expressed as
// changes to the source, which stays the only record of the song.
#include <cstddef>
#include <cstdint>
#include <expected>
#include <string>
#include <string_view>
#include <vector>

namespace lvce::app {

struct Replacement {
  std::size_t offset = 0, length = 0;  // bytes of the UTF-8 source
  std::string text;
};

struct NoteChange {
  std::uint32_t line = 0, column = 0;  // where the note is written
  int midi = 60;                       // what it is now, to notice an out-of-date view
  std::int64_t ticks = 480;
  int new_midi = 60;
  std::int64_t new_ticks = 480;
};

// The replacements that make the change, ordered from the end of the source backwards, so that
// applying them in order keeps the offsets valid. The error says why the note cannot be edited:
// it comes from a loop or function, its pitch or length is computed, or the text has changed.
[[nodiscard]] std::expected<std::vector<Replacement>, std::string> edit_note(std::string_view source, const NoteChange& change);

enum class NoteAction {
  Lyric,   // give it the lyric passed
  Split,   // two notes of half the length
  Rest,    // a rest of the same length
  Remove,  // take it out; later notes of the part move up
};

// The same for the other things done to a note. `change.new_*` are not used; `lyric` only by Lyric.
[[nodiscard]] std::expected<std::vector<Replacement>, std::string> act_on_note(std::string_view source, const NoteChange& change,
                                                                               NoteAction action, std::string_view lyric = {});

// Writes a new note `gap` ticks after the end of the note `after`. A rest written there is used up,
// so that later notes stay put; directly after a note with no rest the later ones move down.
[[nodiscard]] std::expected<std::vector<Replacement>, std::string> add_note(std::string_view source, const NoteChange& after,
                                                                            std::int64_t gap, std::int64_t length, int midi,
                                                                            std::string_view lyric);

}  // namespace lvce::app
