#pragma once
// Reading and measuring WAV audio produced by synthesis backends. Used to check what a resampler
// actually returned (format, length, level, pitch); not a general-purpose audio decoder.
//
// Supported: PCM 16/24/32-bit and IEEE float 32-bit, any channel count (WAVE_FORMAT_EXTENSIBLE
// included). Anything else is reported as an error, never guessed.
#include <cstdint>
#include <expected>
#include <optional>
#include <string>
#include <string_view>

namespace lvce::render {

struct WavInfo {
  std::uint32_t sample_rate = 0;
  std::uint16_t channels = 0;
  std::uint16_t bits_per_sample = 0;
  bool is_float = false;
  std::uint64_t frames = 0;
  double duration_ms = 0.0;
  double peak = 0.0;  // maximum absolute sample over all channels, full scale = 1.0
  double rms = 0.0;   // over all channels
  // Fundamental frequency of the first channel, estimated from the middle of the signal.
  // Absent when the signal is too short, silent or not clearly periodic.
  std::optional<double> f0_hz;
  bool data_truncated = false;  // the data chunk claimed more bytes than the file holds
};

// `bytes` is the whole file. A data chunk that claims more than is present (as streaming writers
// leave it) is clamped and flagged rather than rejected.
[[nodiscard]] std::expected<WavInfo, std::string> analyze_wav(std::string_view bytes);

// Equal-tempered frequency of a MIDI note (A4 = 69 = 440 Hz).
[[nodiscard]] double midi_to_hz(int midi_note) noexcept;

}  // namespace lvce::render
