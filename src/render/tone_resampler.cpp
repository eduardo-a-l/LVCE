#include <lvce/render/tone_resampler.hpp>

#include <algorithm>
#include <cmath>

#include <lvce/render/audio_io.hpp>
#include <lvce/render/wav.hpp>

namespace lvce::render {

BackendCapabilities ToneResampler::capabilities() const {
  BackendCapabilities c;
  c.name = "tone";
  c.in_process = true;
  c.supported_flags = std::vector<std::string>{};  // supports no flags
  return c;
}

std::expected<void, RenderError> ToneResampler::resample(const ResamplerRequest& r, std::stop_token stop) {
  auto err = [](RenderError::Kind kind, std::string message) {
    RenderError e;
    e.kind = kind;
    e.message = std::move(message);
    return std::unexpected(std::move(e));
  };
  if (stop.stop_requested()) return err(RenderError::Kind::Cancelled, "cancelled");
  if (r.output_wav.empty()) return err(RenderError::Kind::InvalidRequest, "no output path");
  if (!(r.length_ms > 0.0) || r.length_ms > 600000.0) return err(RenderError::Kind::InvalidRequest, "invalid length");
  if (r.midi_note < 0 || r.midi_note > 127) return err(RenderError::Kind::InvalidRequest, "pitch out of range");

  const double hz = midi_to_hz(r.midi_note);
  const auto frames = static_cast<std::size_t>(std::llround((r.length_ms + extra_ms_) * rate_ / 1000.0));
  const double attack = std::max(1.0, r.consonant_ms) * rate_ / 1000.0;
  const double amp = 0.5 * std::clamp(r.volume, 0.0, 200.0) / 100.0;
  AudioBuffer out;
  out.sample_rate = rate_;
  out.channels = 1;
  out.samples.resize(frames);
  constexpr double kTwoPi = 6.283185307179586476925286766559;
  const bool bent = std::any_of(r.pitch_bend_cents.begin(), r.pitch_bend_cents.end(), [](int c) { return c != 0; });
  double accumulated = 0.0;
  for (std::size_t i = 0; i < frames; ++i) {
    const double envelope = std::min(1.0, static_cast<double>(i) / attack);
    double phase = kTwoPi * hz * static_cast<double>(i) / rate_;
    if (bent) {
      // Follow the pitch curve (tempo * 96 / 60 points per second) by accumulating phase.
      const double at = static_cast<double>(i) / rate_ * r.tempo_bpm * 96.0 / 60.0;
      const auto k = std::min(static_cast<std::size_t>(at), r.pitch_bend_cents.size() - 1);
      const auto k1 = std::min(k + 1, r.pitch_bend_cents.size() - 1);
      const double f = std::clamp(at - static_cast<double>(k), 0.0, 1.0);
      const double cents = r.pitch_bend_cents[k] * (1.0 - f) + r.pitch_bend_cents[k1] * f;
      phase = accumulated;
      accumulated += kTwoPi * hz * std::exp2(cents / 1200.0) / rate_;
    }
    out.samples[i] = static_cast<float>(amp * envelope * std::sin(phase));
  }
  if (stop.stop_requested()) return err(RenderError::Kind::Cancelled, "cancelled");
  if (const auto w = write_wav_file(r.output_wav, out, WavSampleFormat::Pcm16); !w) {
    return err(RenderError::Kind::OutputMissing, w.error());
  }
  return {};
}

}  // namespace lvce::render
