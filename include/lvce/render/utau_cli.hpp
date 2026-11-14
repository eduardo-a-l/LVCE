#pragma once
// UTAU-style command-line contracts for external resamplers and wavtools, and adapters that
// run such tools through run_process().
//
// STATUS: the argument layouts below follow the documented UTAU conventions but have only been
// verified against LVCE's own fake tools. They must be checked against real resamplers and
// wavtools (opt-in tests on the user's machine) before compatibility is claimed.
#include <chrono>
#include <expected>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace lvce::render {

struct ResamplerRequest {
  std::filesystem::path input_wav;
  std::filesystem::path output_wav;
  int midi_note = 60;  // 60 = C4, the UTAU naming
  double velocity = 100.0;
  std::string flags;
  double offset_ms = 0.0;
  double length_ms = 0.0;  // requested output length
  double consonant_ms = 0.0;
  double cutoff_ms = 0.0;  // may be negative (measured from the end of the sample)
  double volume = 100.0;
  double modulation = 0.0;
  double tempo_bpm = 120.0;
  std::vector<int> pitch_bend_cents;  // each in [-2048, 2047]
};

struct WavtoolEnvelopeTail {  // the optional second half of the envelope arguments
  double overlap_ms = 0.0;
  double p4 = 0.0, p5 = 0.0, v5 = 0.0;
};

struct WavtoolRequest {
  std::filesystem::path output_wav;
  std::filesystem::path input_wav;  // the rendered segment to append
  double stp_ms = 0.0;              // start point inside the segment
  double length_ticks = 0.0;        // note length, 480 ticks per quarter note
  double tempo_bpm = 120.0;
  double overlap_ms = 0.0;          // signed
  double p1 = 0.0, p2 = 0.0, p3 = 0.0;
  double v1 = 0.0, v2 = 100.0, v3 = 100.0, v4 = 0.0;
  std::optional<WavtoolEnvelopeTail> tail;
};

// MIDI note <-> UTAU note name ("C4", "C#4", "A4"). Sharps only; MIDI 0 is "C-1".
[[nodiscard]] std::string utau_note_name(int midi_note);
[[nodiscard]] std::optional<int> parse_utau_note_name(std::string_view name);

// The pitch string: each value as two base64 characters (12-bit two's complement, standard
// alphabet). Run-length compression ("#n#") is optional for encoders and is NOT produced here;
// the decoder rejects it rather than guess its semantics.
[[nodiscard]] std::expected<std::string, std::string> encode_pitch_bend(std::span<const int> cents);
[[nodiscard]] std::expected<std::vector<int>, std::string> decode_pitch_bend(std::string_view s);

// Command-line arguments (excluding argv[0]); the error is a validation message.
[[nodiscard]] std::expected<std::vector<std::string>, std::string> resampler_args(
    const ResamplerRequest& request);
[[nodiscard]] std::expected<std::vector<std::string>, std::string> wavtool_args(
    const WavtoolRequest& request);

class SampleStaging;  // render/sample_staging.hpp

struct ExternalToolConfig {
  std::filesystem::path executable;
  std::chrono::milliseconds timeout{30000};
  // Flags this tool is known to honor. nullopt means "not declared", not "none".
  std::optional<std::vector<std::string>> declared_flags;
  // If set, a resampler input whose path contains non-ASCII characters is copied here first and the
  // staged path is passed instead (see sample_staging.hpp). Leave null to pass paths unchanged.
  std::shared_ptr<const SampleStaging> staging;
};

}  // namespace lvce::render
