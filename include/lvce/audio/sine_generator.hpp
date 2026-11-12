#pragma once
#include <cstdint>

namespace lvce::audio {

// Allocation-free test-tone generator, safe to call from an audio callback.
class SineGenerator {
 public:
  SineGenerator(double sample_rate, double frequency_hz, float amplitude) noexcept;
  void render(float* interleaved, std::uint32_t frames, std::uint32_t channels) noexcept;

 private:
  double phase_ = 0.0;
  double increment_ = 0.0;
  float amplitude_ = 0.0f;
};

}  // namespace lvce::audio
