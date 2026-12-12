#pragma once
// In-memory audio and WAV reading/writing. Decoding handles files produced by external tools, so
// it is strict about bounds: a malformed or truncated file yields an error or a shorter buffer,
// never an out-of-range read.
#include <cstdint>
#include <expected>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace lvce::render {

struct AudioBuffer {
  std::uint32_t sample_rate = 44100;
  std::uint16_t channels = 1;
  std::vector<float> samples;  // interleaved, nominal range [-1, 1]
  bool truncated = false;      // decoded from a file whose data chunk was cut short

  [[nodiscard]] std::uint64_t frames() const noexcept { return channels == 0 ? 0 : samples.size() / channels; }
  [[nodiscard]] double duration_s() const noexcept {
    return sample_rate == 0 ? 0.0 : static_cast<double>(frames()) / static_cast<double>(sample_rate);
  }
};

enum class WavSampleFormat { Pcm16, Pcm24, Float32 };

// Accepts PCM 8/16/24/32-bit and IEEE float 32/64-bit, plain or WAVE_FORMAT_EXTENSIBLE, 1-8
// channels. A data chunk longer than the file (or with a streaming size of 0xFFFFFFFF) is read up to
// the end of the file and marked `truncated`; a partial last frame is dropped. Refuses audio larger
// than 2^28 samples.
[[nodiscard]] std::expected<AudioBuffer, std::string> decode_wav(std::string_view bytes);
[[nodiscard]] std::expected<AudioBuffer, std::string> read_wav_file(const std::filesystem::path& path);

// PCM formats clamp to [-1, 1]; NaN becomes 0. More than two channels use WAVE_FORMAT_EXTENSIBLE.
[[nodiscard]] std::expected<std::string, std::string> encode_wav(const AudioBuffer& audio, WavSampleFormat format);
// Writes to "<path>.tmp" and renames, so a reader never sees a half-written file.
[[nodiscard]] std::expected<void, std::string> write_wav_file(const std::filesystem::path& path, const AudioBuffer& audio,
                                                              WavSampleFormat format);

}  // namespace lvce::render
