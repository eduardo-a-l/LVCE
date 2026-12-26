#pragma once
// The pitch line of one track: notes, the glides between touching ones, and vibrato. Render
// planning samples it into resampler pitch bends; the piano roll draws the same curve.
#include <cstddef>
#include <optional>
#include <vector>

#include <lvce/core/model.hpp>

namespace lvce::render {

struct PitchNote {
  core::Ticks start, end;
  double onset_s = 0, end_s = 0;
  int midi = 60;
  bool linked = false;  // set by link_pitch_notes: the previous note touches this one
  double glide_s = 0;   // half the length of the glide INTO this note
  std::optional<core::Vibrato> vibrato{};
};

// Decides which notes glide into each other. `line` must be in time order.
void link_pitch_notes(std::vector<PitchNote>& line, double portamento_ms);

// Pitch in cents (MIDI note * 100) at time t, within the phrase that contains line[at].
[[nodiscard]] double pitch_at(const std::vector<PitchNote>& line, std::size_t at, double t);

}  // namespace lvce::render
