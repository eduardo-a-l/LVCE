#include <lvce/audio/sine_generator.hpp>

#include <cmath>
#include <numbers>

namespace lvce::audio {

SineGenerator::SineGenerator(double sample_rate, double frequency_hz, float amplitude) noexcept
    : increment_(2.0 * std::numbers::pi * frequency_hz / sample_rate), amplitude_(amplitude) {}

void SineGenerator::render(float* out, std::uint32_t frames, std::uint32_t channels) noexcept {
  for (std::uint32_t i = 0; i < frames; ++i) {
    const auto v = static_cast<float>(std::sin(phase_)) * amplitude_;
    phase_ += increment_;
    if (phase_ >= 2.0 * std::numbers::pi) phase_ -= 2.0 * std::numbers::pi;
    for (std::uint32_t c = 0; c < channels; ++c) out[i * channels + c] = v;
  }
}

}  // namespace lvce::audio
