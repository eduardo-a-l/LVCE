#include <lvce/render/mixer.hpp>

#include <algorithm>
#include <cmath>

namespace lvce::render {

AudioBuffer convert_audio(const AudioBuffer& in, std::uint32_t rate, std::uint16_t channels) {
  if (in.sample_rate == rate && in.channels == channels) return in;
  const std::uint16_t cin = std::max<std::uint16_t>(in.channels, 1);
  const std::uint64_t frames_in = in.frames();
  // 1. channels
  AudioBuffer mid;
  mid.sample_rate = in.sample_rate;
  mid.channels = channels;
  mid.samples.resize(static_cast<std::size_t>(frames_in * channels));
  for (std::uint64_t f = 0; f < frames_in; ++f) {
    float mono = 0.0F;
    if (cin != channels) {
      for (std::uint16_t c = 0; c < cin; ++c) mono += in.samples[static_cast<std::size_t>(f * cin + c)];
      mono /= static_cast<float>(cin);
    }
    for (std::uint16_t c = 0; c < channels; ++c) {
      mid.samples[static_cast<std::size_t>(f * channels + c)] = cin == channels ? in.samples[static_cast<std::size_t>(f * cin + c)] : mono;
    }
  }
  if (in.sample_rate == rate || frames_in == 0) {
    mid.sample_rate = rate;
    return mid;
  }
  // 2. rate (linear interpolation)
  AudioBuffer out;
  out.sample_rate = rate;
  out.channels = channels;
  const auto frames_out = static_cast<std::uint64_t>(std::llround(static_cast<double>(frames_in) * rate / in.sample_rate));
  out.samples.resize(static_cast<std::size_t>(frames_out * channels));
  const double step = static_cast<double>(in.sample_rate) / rate;
  for (std::uint64_t f = 0; f < frames_out; ++f) {
    const double pos = static_cast<double>(f) * step;
    const auto i0 = std::min<std::uint64_t>(static_cast<std::uint64_t>(pos), frames_in - 1);
    const auto i1 = std::min<std::uint64_t>(i0 + 1, frames_in - 1);
    const auto frac = static_cast<float>(pos - static_cast<double>(i0));
    for (std::uint16_t c = 0; c < channels; ++c) {
      const float a = mid.samples[static_cast<std::size_t>(i0 * channels + c)];
      const float b = mid.samples[static_cast<std::size_t>(i1 * channels + c)];
      out.samples[static_cast<std::size_t>(f * channels + c)] = a + (b - a) * frac;
    }
  }
  return out;
}

MixResult mix(std::span<const MixSegment> segments, const MixOptions& options) {
  MixResult result;
  const std::uint32_t rate = std::max<std::uint32_t>(options.sample_rate, 1);
  const std::uint16_t channels = std::clamp<std::uint16_t>(options.channels, 1, 8);
  result.audio.sample_rate = rate;
  result.audio.channels = channels;

  double min_start = -options.least_pre_roll_s;
  double max_end = options.least_end_s;
  bool any = false;
  for (const auto& s : segments) {
    if (!s.audio || !(s.audible_s > 0)) continue;
    any = true;
    min_start = std::min(min_start, s.start_s);
    max_end = std::max(max_end, s.start_s + s.audible_s);
  }
  if (!any) return result;
  result.pre_roll_s = -min_start;
  const auto total_frames = static_cast<std::uint64_t>(std::ceil((max_end + result.pre_roll_s) * rate)) + 1;
  constexpr std::uint64_t kMaxFrames = (std::uint64_t{1} << 28) / 8;
  if (total_frames > kMaxFrames) {
    result.diagnostics.push_back({MixDiagnostic::Severity::Warning, "mix.too-long", "the mix would be too long and was not produced"});
    return result;
  }
  std::vector<float> acc(static_cast<std::size_t>(total_frames * channels), 0.0F);
  const auto linear_gain = static_cast<float>(std::pow(10.0, options.gain_db / 20.0));

  for (const auto& s : segments) {
    if (!s.audio || !(s.audible_s > 0)) continue;
    const AudioBuffer src = convert_audio(*s.audio, rate, channels);
    const auto want = static_cast<std::uint64_t>(std::llround(s.audible_s * rate));
    const std::uint64_t have = src.frames();
    const std::uint64_t take = std::min(want, have);
    if (have < want) {
      result.diagnostics.push_back({MixDiagnostic::Severity::Warning, "mix.segment-short",
                                    "the rendered audio for '" + s.label + "' is " + std::to_string(static_cast<double>(want - have) / rate * 1000.0) +
                                        " ms shorter than planned; the end is silent"});
    }
    const auto start_frame = static_cast<std::uint64_t>(std::max<std::int64_t>(0, std::llround((s.start_s + result.pre_roll_s) * rate)));
    const auto fade_in = static_cast<std::uint64_t>(std::llround(std::max(0.0, s.fade_in_s) * rate));
    const auto fade_out = static_cast<std::uint64_t>(std::llround(std::max(0.0, s.fade_out_s) * rate));
    for (std::uint64_t i = 0; i < take; ++i) {
      const std::uint64_t at = start_frame + i;
      if (at >= total_frames) break;
      float g = linear_gain * static_cast<float>(s.gain);
      if (i < fade_in) g *= static_cast<float>(i) / static_cast<float>(fade_in);
      if (fade_out > 0 && i + fade_out >= want) {
        const std::uint64_t j = i + fade_out - want;  // 0 at the start of the fade-out
        g *= static_cast<float>(fade_out - j) / static_cast<float>(fade_out);
      }
      for (std::uint16_t c = 0; c < channels; ++c) {
        float side = 1.0F;
        if (channels == 2) side = static_cast<float>(std::clamp(c == 0 ? 1.0 - s.pan : 1.0 + s.pan, 0.0, 1.0));
        acc[static_cast<std::size_t>(at * channels + c)] += src.samples[static_cast<std::size_t>(i * channels + c)] * g * side;
      }
    }
  }
  float peak = 0.0F;
  for (const float v : acc) peak = std::max(peak, std::fabs(v));
  result.peak = static_cast<double>(peak);
  if (peak > 1.0F) {
    result.diagnostics.push_back({MixDiagnostic::Severity::Warning, "mix.clipping",
                                  "the mix peaks at " + std::to_string(static_cast<double>(peak)) + " (above full scale); lower the gain or the output will clip"});
  }
  result.audio.samples = std::move(acc);
  return result;
}

}  // namespace lvce::render
