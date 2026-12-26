#pragma once
// The notes and beat grid of a song, for display. Needs no voicebank and renders nothing.
#include <cstdint>
#include <string>
#include <vector>

#include <lvce/core/model.hpp>

namespace lvce::app {

struct OutlineNote {
  double start_s = 0;
  double end_s = 0;
  int midi = 60;
  std::string lyric;
  std::uint32_t track = 0;
  std::uint32_t line = 0;  // where the note is written; 1-based, 0 = unknown
  std::uint32_t column = 0;
  // The sung pitch in (fractional) MIDI notes, evenly spaced from start_s to end_s, with the glides
  // and vibrato the renderer uses. Empty for a silent note.
  std::vector<float> pitch;
  std::int64_t ticks = 0;  // written length
};

struct GridLine {
  double time_s = 0;
  bool bar = false;  // first beat of a bar
};

struct Outline {
  std::vector<OutlineNote> notes;  // in order of start time
  std::vector<GridLine> grid;      // every beat up to the end of the bar holding the last note
  std::vector<std::string> tracks{};  // names, indexed by OutlineNote::track
};

[[nodiscard]] Outline outline_of(const core::Project& project);

// Compiles `source`; false (leaving `out` alone) if it has errors.
[[nodiscard]] bool outline_of_source(const std::string& source, Outline& out);

}  // namespace lvce::app
