#include <lvce/render/audio_io.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <iterator>
#include <system_error>

namespace lvce::render {
namespace {

constexpr std::uint64_t kMaxSamples = std::uint64_t{1} << 28;

std::uint32_t u16(std::string_view b, std::size_t o) {
  return static_cast<std::uint32_t>(static_cast<unsigned char>(b[o])) |
         (static_cast<std::uint32_t>(static_cast<unsigned char>(b[o + 1])) << 8);
}
std::uint32_t u32(std::string_view b, std::size_t o) { return u16(b, o) | (u16(b, o + 2) << 16); }

void put16(std::string& s, std::uint32_t v) {
  s.push_back(static_cast<char>(v & 0xFFU));
  s.push_back(static_cast<char>((v >> 8) & 0xFFU));
}
void put32(std::string& s, std::uint32_t v) {
  put16(s, v & 0xFFFFU);
  put16(s, v >> 16);
}

float finite(float v) { return std::isfinite(v) ? v : 0.0F; }

}  // namespace

std::expected<AudioBuffer, std::string> decode_wav(std::string_view b) {
  if (b.size() < 12 || b.substr(0, 4) != "RIFF" || b.substr(8, 4) != "WAVE") return std::unexpected("not a RIFF/WAVE file");
  bool have_fmt = false;
  std::uint32_t tag = 0, channels = 0, rate = 0, bits = 0, block_align = 0;
  std::size_t pos = 12;
  while (pos + 8 <= b.size()) {
    const std::string_view id = b.substr(pos, 4);
    const std::uint64_t size = u32(b, pos + 4);
    const std::size_t body = pos + 8;
    if (id == "fmt ") {
      if (size < 16 || body + 16 > b.size()) return std::unexpected("fmt chunk is too short");
      tag = u16(b, body);
      channels = u16(b, body + 2);
      rate = u32(b, body + 4);
      block_align = u16(b, body + 12);
      bits = u16(b, body + 14);
      if (tag == 0xFFFE) {  // extensible: the real format is the first two bytes of the sub-format GUID
        if (size < 40 || body + 26 > b.size()) return std::unexpected("extensible fmt chunk is too short");
        tag = u16(b, body + 24);
      }
      have_fmt = true;
    } else if (id == "data") {
      if (!have_fmt) return std::unexpected("data chunk before fmt chunk");
      if (channels < 1 || channels > 8) return std::unexpected("unsupported channel count " + std::to_string(channels));
      if (rate < 1 || rate > 768000) return std::unexpected("unsupported sample rate " + std::to_string(rate));
      const bool pcm = tag == 1 && (bits == 8 || bits == 16 || bits == 24 || bits == 32);
      const bool flt = tag == 3 && (bits == 32 || bits == 64);
      if (!pcm && !flt) return std::unexpected("unsupported sample format (tag " + std::to_string(tag) + ", " + std::to_string(bits) + " bits)");
      const std::uint32_t bytes_per_sample = bits / 8;
      if (block_align != channels * bytes_per_sample) return std::unexpected("inconsistent block alignment");
      AudioBuffer out;
      out.sample_rate = rate;
      out.channels = static_cast<std::uint16_t>(channels);
      const std::uint64_t available = b.size() - body;
      std::uint64_t data_bytes = size;
      if (size > available || size == 0xFFFFFFFFULL) {
        data_bytes = available;
        out.truncated = true;
      }
      const std::uint64_t frames = data_bytes / block_align;
      if (frames * channels > kMaxSamples) return std::unexpected("audio is too large");
      out.samples.resize(static_cast<std::size_t>(frames * channels));
      const std::size_t n = out.samples.size();
      for (std::size_t i = 0; i < n; ++i) {
        const std::size_t o = body + i * bytes_per_sample;
        float v = 0.0F;
        if (flt && bits == 32) {
          const std::uint32_t raw = u32(b, o);
          float f;
          std::memcpy(&f, &raw, sizeof f);
          v = finite(f);
        } else if (flt) {
          const std::uint64_t raw = static_cast<std::uint64_t>(u32(b, o)) | (static_cast<std::uint64_t>(u32(b, o + 4)) << 32);
          double d;
          std::memcpy(&d, &raw, sizeof d);
          v = finite(static_cast<float>(d));
        } else if (bits == 8) {
          v = (static_cast<float>(static_cast<unsigned char>(b[o])) - 128.0F) / 128.0F;
        } else if (bits == 16) {
          v = static_cast<float>(static_cast<std::int16_t>(u16(b, o))) / 32768.0F;
        } else if (bits == 24) {
          std::int32_t x = static_cast<std::int32_t>(u16(b, o) | (static_cast<std::uint32_t>(static_cast<unsigned char>(b[o + 2])) << 16));
          if (x & 0x800000) x -= 0x1000000;
          v = static_cast<float>(x) / 8388608.0F;
        } else {
          v = static_cast<float>(static_cast<double>(static_cast<std::int32_t>(u32(b, o))) / 2147483648.0);
        }
        out.samples[i] = v;
      }
      return out;
    }
    const std::uint64_t next = static_cast<std::uint64_t>(body) + size + (size & 1U);
    if (next > b.size()) break;
    pos = static_cast<std::size_t>(next);
  }
  return std::unexpected(have_fmt ? "no data chunk" : "no fmt chunk");
}

std::expected<AudioBuffer, std::string> read_wav_file(const std::filesystem::path& path) {
  std::ifstream in(path, std::ios::binary);
  if (!in) return std::unexpected("cannot open " + path.string());
  std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  return decode_wav(bytes);
}

std::expected<std::string, std::string> encode_wav(const AudioBuffer& a, WavSampleFormat format) {
  if (a.channels < 1 || a.channels > 8) return std::unexpected("unsupported channel count");
  if (a.sample_rate < 1) return std::unexpected("invalid sample rate");
  const std::uint32_t bits = format == WavSampleFormat::Pcm16 ? 16 : format == WavSampleFormat::Pcm24 ? 24 : 32;
  const std::uint32_t bytes_per_sample = bits / 8;
  const std::uint64_t data_bytes = static_cast<std::uint64_t>(a.samples.size() / a.channels) * a.channels * bytes_per_sample;
  const bool extensible = a.channels > 2;
  const std::uint32_t fmt_size = extensible ? 40 : 16;
  if (data_bytes + 4 + 8 + fmt_size + 8 > 0xFFFFFFFFULL) return std::unexpected("audio is too large for a WAV file");
  std::string out;
  out.reserve(static_cast<std::size_t>(data_bytes) + 68);
  out += "RIFF";
  put32(out, static_cast<std::uint32_t>(4 + 8 + fmt_size + 8 + data_bytes));
  out += "WAVEfmt ";
  put32(out, fmt_size);
  const std::uint32_t tag = format == WavSampleFormat::Float32 ? 3U : 1U;
  put16(out, extensible ? 0xFFFEU : tag);
  put16(out, a.channels);
  put32(out, a.sample_rate);
  put32(out, a.sample_rate * a.channels * bytes_per_sample);
  put16(out, a.channels * bytes_per_sample);
  put16(out, bits);
  if (extensible) {
    put16(out, 22);
    put16(out, bits);
    put32(out, 0);  // channel mask: unspecified
    put16(out, tag);
    static const unsigned char guid_tail[14] = {0x00, 0x00, 0x00, 0x00, 0x10, 0x00, 0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71};
    for (const unsigned char c : guid_tail) out.push_back(static_cast<char>(c));
  }
  out += "data";
  put32(out, static_cast<std::uint32_t>(data_bytes));
  const std::size_t n = static_cast<std::size_t>(data_bytes / bytes_per_sample);
  for (std::size_t i = 0; i < n; ++i) {
    const float s = finite(a.samples[i]);
    if (format == WavSampleFormat::Float32) {
      std::uint32_t raw;
      std::memcpy(&raw, &s, sizeof raw);
      put32(out, raw);
    } else {
      // Scale by 2^(bits-1), the exact inverse of decoding, and clamp to the representable range
      // (so +1.0 becomes the largest positive value, and 16-bit audio round-trips exactly).
      if (format == WavSampleFormat::Pcm16) {
        const float scaled = std::clamp(s * 32768.0F, -32768.0F, 32767.0F);
        put16(out, static_cast<std::uint32_t>(static_cast<std::uint16_t>(static_cast<std::int16_t>(std::lrintf(scaled)))));
      } else {
        const float scaled = std::clamp(s * 8388608.0F, -8388608.0F, 8388607.0F);
        const auto v = static_cast<std::int32_t>(std::lrintf(scaled));
        const auto u = static_cast<std::uint32_t>(v) & 0xFFFFFFU;
        put16(out, u & 0xFFFFU);
        out.push_back(static_cast<char>((u >> 16) & 0xFFU));
      }
    }
  }
  return out;
}

std::expected<void, std::string> write_wav_file(const std::filesystem::path& path, const AudioBuffer& audio, WavSampleFormat format) {
  const auto bytes = encode_wav(audio, format);
  if (!bytes) return std::unexpected(bytes.error());
  std::error_code ec;
  if (path.has_parent_path()) std::filesystem::create_directories(path.parent_path(), ec);
  std::filesystem::path tmp = path;
  tmp += ".tmp";
  {
    std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
    if (!out) return std::unexpected("cannot write " + tmp.string());
    out.write(bytes->data(), static_cast<std::streamsize>(bytes->size()));
    if (!out) return std::unexpected("write failed for " + tmp.string());
  }
  std::filesystem::rename(tmp, path, ec);
  if (ec) {  // Windows cannot rename over an existing file
    std::filesystem::remove(path, ec);
    std::filesystem::rename(tmp, path, ec);
    if (ec) return std::unexpected("cannot move " + tmp.string() + " to " + path.string() + ": " + ec.message());
  }
  return {};
}

}  // namespace lvce::render
