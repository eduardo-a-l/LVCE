#include <lvce/render/utau_cli.hpp>

#include <array>
#include <cmath>
#include <format>

namespace lvce::render {
namespace {

constexpr std::string_view kB64 = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
constexpr std::array<const char*, 12> kNames = {"C",  "C#", "D",  "D#", "E",  "F",
                                                "F#", "G",  "G#", "A",  "A#", "B"};

std::string num(double v) { return std::format("{}", v); }  // locale-independent, shortest

std::string utf8(const std::filesystem::path& p) {
  const auto u = p.u8string();
  return {reinterpret_cast<const char*>(u.data()), u.size()};
}

bool finite(std::initializer_list<double> values) {
  for (const double v : values) {
    if (!std::isfinite(v)) return false;
  }
  return true;
}

}  // namespace

std::string utau_note_name(int midi_note) {
  const int octave = (midi_note >= 0 ? midi_note / 12 : -((11 - midi_note) / 12)) - 1;
  const int semitone = ((midi_note % 12) + 12) % 12;
  return std::string(kNames[static_cast<std::size_t>(semitone)]) + std::to_string(octave);
}

std::optional<int> parse_utau_note_name(std::string_view name) {
  if (name.empty()) return std::nullopt;
  int semitone = 0;
  switch (name.front()) {
    case 'C': semitone = 0; break;
    case 'D': semitone = 2; break;
    case 'E': semitone = 4; break;
    case 'F': semitone = 5; break;
    case 'G': semitone = 7; break;
    case 'A': semitone = 9; break;
    case 'B': semitone = 11; break;
    default: return std::nullopt;
  }
  std::string_view rest = name.substr(1);
  if (!rest.empty() && rest.front() == '#') {
    ++semitone;
    rest.remove_prefix(1);
  }
  bool negative = false;
  if (!rest.empty() && rest.front() == '-') {
    negative = true;
    rest.remove_prefix(1);
  }
  if (rest.empty() || rest.size() > 2) return std::nullopt;
  int octave = 0;
  for (const char c : rest) {
    if (c < '0' || c > '9') return std::nullopt;
    octave = octave * 10 + (c - '0');
  }
  if (negative) octave = -octave;
  const int midi = (octave + 1) * 12 + semitone;
  if (midi < 0 || midi > 127) return std::nullopt;
  return midi;
}

std::expected<std::string, std::string> encode_pitch_bend(std::span<const int> cents) {
  std::string out;
  out.reserve(cents.size() * 2);
  for (const int v : cents) {
    if (v < -2048 || v > 2047) {
      return std::unexpected("pitch bend value out of range [-2048, 2047]: " + std::to_string(v));
    }
    const int u = v < 0 ? v + 4096 : v;
    out += kB64[static_cast<std::size_t>(u >> 6)];
    out += kB64[static_cast<std::size_t>(u & 63)];
  }
  return out;
}

std::expected<std::vector<int>, std::string> decode_pitch_bend(std::string_view s) {
  if (s.find('#') != std::string_view::npos) {
    return std::unexpected("run-length encoded pitch strings are not supported");
  }
  if (s.size() % 2 != 0) return std::unexpected("pitch string has odd length");
  const auto index = [](char c) { return kB64.find(c); };
  std::vector<int> out;
  out.reserve(s.size() / 2);
  for (std::size_t i = 0; i < s.size(); i += 2) {
    const auto hi = index(s[i]);
    const auto lo = index(s[i + 1]);
    if (hi == std::string_view::npos || lo == std::string_view::npos) {
      return std::unexpected("invalid base64 character in pitch string");
    }
    const int u = static_cast<int>(hi) * 64 + static_cast<int>(lo);
    out.push_back(u >= 2048 ? u - 4096 : u);
  }
  return out;
}

std::expected<std::vector<std::string>, std::string> resampler_args(const ResamplerRequest& r) {
  if (r.input_wav.empty()) return std::unexpected("resampler: input path is empty");
  if (r.output_wav.empty()) return std::unexpected("resampler: output path is empty");
  if (r.midi_note < 0 || r.midi_note > 127) return std::unexpected("resampler: MIDI note out of range");
  if (!finite({r.velocity, r.offset_ms, r.length_ms, r.consonant_ms, r.cutoff_ms, r.volume,
               r.modulation, r.tempo_bpm})) {
    return std::unexpected("resampler: a numeric parameter is not finite");
  }
  if (r.length_ms <= 0.0) return std::unexpected("resampler: length must be positive");
  if (r.tempo_bpm <= 0.0) return std::unexpected("resampler: tempo must be positive");
  auto pitch = encode_pitch_bend(r.pitch_bend_cents);
  if (!pitch) return std::unexpected("resampler: " + pitch.error());

  // in, out, pitch, velocity, flags, offset, length, consonant, cutoff, volume, modulation,
  // !tempo, pitch string
  return std::vector<std::string>{utf8(r.input_wav),   utf8(r.output_wav),  utau_note_name(r.midi_note),
                                  num(r.velocity),     r.flags,             num(r.offset_ms),
                                  num(r.length_ms),    num(r.consonant_ms), num(r.cutoff_ms),
                                  num(r.volume),       num(r.modulation),   "!" + num(r.tempo_bpm),
                                  std::move(*pitch)};
}

std::expected<std::vector<std::string>, std::string> wavtool_args(const WavtoolRequest& r) {
  if (r.input_wav.empty()) return std::unexpected("wavtool: input path is empty");
  if (r.output_wav.empty()) return std::unexpected("wavtool: output path is empty");
  if (!finite({r.stp_ms, r.length_ticks, r.tempo_bpm, r.overlap_ms, r.p1, r.p2, r.p3, r.v1, r.v2,
               r.v3, r.v4})) {
    return std::unexpected("wavtool: a numeric parameter is not finite");
  }
  if (r.tail && !finite({r.tail->overlap_ms, r.tail->p4, r.tail->p5, r.tail->v5})) {
    return std::unexpected("wavtool: a numeric parameter is not finite");
  }
  if (r.length_ticks <= 0.0) return std::unexpected("wavtool: length must be positive");
  if (r.tempo_bpm <= 0.0) return std::unexpected("wavtool: tempo must be positive");

  // out, in, stp, length@tempo+/-overlap, p1 p2 p3 v1 v2 v3 v4 [overlap p4 p5 v5]
  const std::string length = num(r.length_ticks) + "@" + num(r.tempo_bpm) +
                             (r.overlap_ms < 0.0 ? "-" : "+") + num(std::fabs(r.overlap_ms));
  std::vector<std::string> args = {utf8(r.output_wav), utf8(r.input_wav), num(r.stp_ms), length,
                                   num(r.p1),          num(r.p2),         num(r.p3),     num(r.v1),
                                   num(r.v2),          num(r.v3),         num(r.v4)};
  if (r.tail) {
    args.push_back(num(r.tail->overlap_ms));
    args.push_back(num(r.tail->p4));
    args.push_back(num(r.tail->p5));
    args.push_back(num(r.tail->v5));
  }
  return args;
}

}  // namespace lvce::render
