#pragma once
// Offline mixing of rendered segments into one buffer (spec 3.5). This runs outside the audio
// callback (it is for export and for preparing playback buffers).
//
// Each segment is placed sample-accurately at start_s, trimmed to audible_s (a resampler returns
// more audio than requested), faded in and out linearly, converted to the output rate/channels,
// and summed. Linear fades are complementary: a fade-out and the next segment's fade-in of the same
// length sum to exactly 1, so a crossfade between two steady signals stays steady.
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

#include <lvce/render/audio_io.hpp>

namespace lvce::render {

struct MixSegment {
  double start_s = 0;    // timeline position of the segment's first sample (may be negative: pre-roll)
  double audible_s = 0;  // how much of the audio to use, counted from its start
  double fade_in_s = 0;
  double fade_out_s = 0;
  double gain = 1.0;  // linear, on top of MixOptions::gain_db
  std::shared_ptr<const AudioBuffer> audio;  // null: skipped
  std::string label;                         // for diagnostics, e.g. the alias
  // -1 (left) .. 1 (right), for stereo output. The centre leaves both sides as they are; panning
  // turns the far side down.
  double pan = 0.0;
};

struct MixOptions {
  std::uint32_t sample_rate = 44100;
  std::uint16_t channels = 1;  // 1 or 2 (mono sources are duplicated for 2)
  double gain_db = 0.0;
  // The mix reaches at least this far before time zero and after it, whatever the segments are.
  double least_pre_roll_s = 0;
  double least_end_s = 0;
};

struct MixDiagnostic {
  enum class Severity { Note, Warning };
  Severity severity = Severity::Warning;
  std::string code;  // "mix.segment-short", "mix.clipping"
  std::string message;
};

struct MixResult {
  AudioBuffer audio;      // time zero of the timeline is at frame pre_roll_s * sample_rate
  double pre_roll_s = 0;  // audio before time zero (from segments that start before it)
  double peak = 0;        // largest absolute sample before any clipping
  std::vector<MixDiagnostic> diagnostics;
};

[[nodiscard]] MixResult mix(std::span<const MixSegment> segments, const MixOptions& options = {});

// Sample-rate conversion (linear interpolation) and channel conversion (mono <-> N by duplicating or
// averaging). Linear interpolation is adequate for the 44.1/48 kHz material this handles but is not
// a high-quality resampler.
[[nodiscard]] AudioBuffer convert_audio(const AudioBuffer& in, std::uint32_t sample_rate, std::uint16_t channels);

}  // namespace lvce::render
