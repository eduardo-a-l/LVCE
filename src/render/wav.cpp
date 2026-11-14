#include <lvce/render/wav.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

namespace lvce::render {
namespace {

std::uint32_t le16(const char* p) {
  return static_cast<unsigned char>(p[0]) | (static_cast<std::uint32_t>(static_cast<unsigned char>(p[1])) << 8);
}
std::uint32_t le32(const char* p) { return le16(p) | (le16(p + 2) << 16); }

// Autocorrelation pitch estimate over a window from the middle of the signal.
std::optional<double> estimate_f0(const std::vector<double>& x, double rate) {
  constexpr std::size_t kWindow = 4096;
  const auto min_lag = static_cast<std::size_t>(rate / 1000.0);  // up to 1000 Hz
  const auto max_lag = static_cast<std::size_t>(rate / 50.0);     // down to 50 Hz
  if (min_lag < 2 || x.size() < kWindow + max_lag + 2) return std::nullopt;

  const std::size_t start = (x.size() - kWindow - max_lag) / 2;
  const double* w = x.data() + start;
  double energy = 0.0;
  for (std::size_t i = 0; i < kWindow; ++i) energy += w[i] * w[i];
  if (energy < 1e-9) return std::nullopt;

  std::vector<double> r(max_lag + 2, 0.0);
  for (std::size_t lag = min_lag; lag <= max_lag + 1; ++lag) {
    double num = 0.0, e2 = 0.0;
    for (std::size_t i = 0; i < kWindow; ++i) {
      num += w[i] * w[i + lag];
      e2 += w[i + lag] * w[i + lag];
    }
    r[lag] = e2 > 1e-12 ? num / std::sqrt(energy * e2) : 0.0;
  }
  double best = 0.0;
  for (std::size_t lag = min_lag; lag <= max_lag; ++lag) best = std::max(best, r[lag]);
  if (best < 0.5) return std::nullopt;
  // Take the first strong local maximum, not the global one, to avoid picking a subharmonic.
  std::size_t pick = 0;
  for (std::size_t lag = min_lag + 1; lag <= max_lag; ++lag) {
    if (r[lag] >= 0.9 * best && r[lag] >= r[lag - 1] && r[lag] >= r[lag + 1]) {
      pick = lag;
      break;
    }
  }
  if (pick == 0) return std::nullopt;
  // Parabolic interpolation around the peak for sub-sample accuracy.
  const double a = r[pick - 1], b = r[pick], c = r[pick + 1];
  const double denom = a - 2 * b + c;
  const double shift = std::abs(denom) > 1e-12 ? 0.5 * (a - c) / denom : 0.0;
  return rate / (static_cast<double>(pick) + shift);
}

}  // namespace

double midi_to_hz(int midi_note) noexcept { return 440.0 * std::pow(2.0, (midi_note - 69) / 12.0); }

std::expected<WavInfo, std::string> analyze_wav(std::string_view bytes) {
  if (bytes.size() < 12 || std::memcmp(bytes.data(), "RIFF", 4) != 0 || std::memcmp(bytes.data() + 8, "WAVE", 4) != 0) {
    return std::unexpected("not a RIFF/WAVE file");
  }
  WavInfo info;
  std::uint32_t format_tag = 0;
  bool have_fmt = false;
  std::size_t pos = 12;
  std::size_t data_pos = 0, data_len = 0;
  bool have_data = false;
  while (pos + 8 <= bytes.size()) {
    const char* id = bytes.data() + pos;
    std::size_t len = le32(bytes.data() + pos + 4);
    const std::size_t body = pos + 8;
    if (std::memcmp(id, "fmt ", 4) == 0) {
      if (len < 16 || body + 16 > bytes.size()) return std::unexpected("fmt chunk is truncated");
      format_tag = le16(bytes.data() + body);
      info.channels = static_cast<std::uint16_t>(le16(bytes.data() + body + 2));
      info.sample_rate = le32(bytes.data() + body + 4);
      info.bits_per_sample = static_cast<std::uint16_t>(le16(bytes.data() + body + 14));
      if (format_tag == 0xFFFE) {  // extensible: the real format is the first two bytes of the sub-format GUID
        if (len < 40 || body + 26 > bytes.size()) return std::unexpected("extensible fmt chunk is truncated");
        format_tag = le16(bytes.data() + body + 24);
      }
      have_fmt = true;
    } else if (std::memcmp(id, "data", 4) == 0) {
      have_data = true;
      data_pos = body;
      if (len > bytes.size() - body) {
        len = bytes.size() - body;
        info.data_truncated = true;
      }
      data_len = len;
      break;
    }
    pos = body + len + (len & 1U);  // chunks are word-aligned
  }
  if (!have_fmt) return std::unexpected("missing fmt chunk");
  if (!have_data) return std::unexpected("missing data chunk");
  if (info.channels == 0 || info.sample_rate == 0) return std::unexpected("invalid fmt chunk");
  info.is_float = format_tag == 3;
  const bool pcm = format_tag == 1;
  if (!(pcm && (info.bits_per_sample == 16 || info.bits_per_sample == 24 || info.bits_per_sample == 32)) &&
      !(info.is_float && info.bits_per_sample == 32)) {
    return std::unexpected("unsupported WAV format (tag " + std::to_string(format_tag) + ", " +
                           std::to_string(info.bits_per_sample) + " bits)");
  }

  const std::size_t bytes_per_sample = info.bits_per_sample / 8U;
  const std::size_t frame_bytes = bytes_per_sample * info.channels;
  info.frames = data_len / frame_bytes;
  info.duration_ms = 1000.0 * static_cast<double>(info.frames) / info.sample_rate;

  std::vector<double> first_channel;
  first_channel.reserve(static_cast<std::size_t>(info.frames));
  double sum_sq = 0.0;
  const char* p = bytes.data() + data_pos;
  for (std::uint64_t f = 0; f < info.frames; ++f) {
    for (std::uint16_t c = 0; c < info.channels; ++c, p += bytes_per_sample) {
      double v = 0.0;
      if (info.is_float) {
        float fl;
        std::memcpy(&fl, p, 4);
        v = static_cast<double>(fl);
      } else if (info.bits_per_sample == 16) {
        v = static_cast<std::int16_t>(le16(p)) / 32768.0;
      } else if (info.bits_per_sample == 24) {
        std::int32_t s = static_cast<std::int32_t>((static_cast<unsigned char>(p[0])) | (static_cast<unsigned char>(p[1]) << 8) |
                                                   (static_cast<unsigned char>(p[2]) << 16));
        if (s & 0x800000) s -= 0x1000000;
        v = s / 8388608.0;
      } else {
        v = static_cast<std::int32_t>(le32(p)) / 2147483648.0;
      }
      if (!std::isfinite(v)) return std::unexpected("WAV contains a non-finite sample");
      info.peak = std::max(info.peak, std::abs(v));
      sum_sq += v * v;
      if (c == 0) first_channel.push_back(v);
    }
  }
  if (info.frames > 0) info.rms = std::sqrt(sum_sq / static_cast<double>(info.frames * info.channels));
  info.f0_hz = estimate_f0(first_channel, info.sample_rate);
  return info;
}

}  // namespace lvce::render
