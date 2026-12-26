#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

#include <lvce/render/audio_io.hpp>
#include <lvce/render/mixer.hpp>
#include <lvce/render/tone_resampler.hpp>
#include <lvce/render/wav.hpp>

using namespace lvce::render;
using Catch::Matchers::WithinAbs;
namespace fs = std::filesystem;

namespace {

struct TempDir {
  fs::path path;
  TempDir() {
    static int counter = 0;
    path = fs::temp_directory_path() /
           ("lvce_mix_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + "_" + std::to_string(counter++));
    fs::create_directories(path);
  }
  ~TempDir() {
    std::error_code ec;
    fs::remove_all(path, ec);
  }
};

AudioBuffer constant(float value, std::size_t frames, std::uint32_t rate = 44100, std::uint16_t channels = 1) {
  AudioBuffer a;
  a.sample_rate = rate;
  a.channels = channels;
  a.samples.assign(frames * channels, value);
  return a;
}

std::shared_ptr<const AudioBuffer> share(AudioBuffer a) { return std::make_shared<const AudioBuffer>(std::move(a)); }

MixSegment seg(double start, double audible, std::shared_ptr<const AudioBuffer> audio, double fin = 0, double fout = 0, std::string label = "x") {
  MixSegment s;
  s.start_s = start;
  s.audible_s = audible;
  s.fade_in_s = fin;
  s.fade_out_s = fout;
  s.audio = std::move(audio);
  s.label = std::move(label);
  return s;
}

void put16(std::string& s, unsigned v) {
  s.push_back(static_cast<char>(v & 0xFF));
  s.push_back(static_cast<char>((v >> 8) & 0xFF));
}
void put32(std::string& s, unsigned v) {
  put16(s, v & 0xFFFF);
  put16(s, v >> 16);
}

// Hand-built WAV, independent of the encoder under test.
std::string raw_wav(unsigned tag, unsigned channels, unsigned rate, unsigned bits, const std::string& data, bool declare_size = true) {
  std::string fmt;
  put16(fmt, tag);
  put16(fmt, channels);
  put32(fmt, rate);
  put32(fmt, rate * channels * bits / 8);
  put16(fmt, channels * bits / 8);
  put16(fmt, bits);
  std::string out = "RIFF";
  put32(out, static_cast<unsigned>(4 + 8 + fmt.size() + 8 + data.size()));
  out += "WAVEfmt ";
  put32(out, static_cast<unsigned>(fmt.size()));
  out += fmt;
  out += "data";
  put32(out, declare_size ? static_cast<unsigned>(data.size()) : 0xFFFFFFFFU);
  out += data;
  return out;
}

}  // namespace

TEST_CASE("wav: decoding each supported format", "[audio][wav]") {
  SECTION("8-bit unsigned") {
    const auto a = decode_wav(raw_wav(1, 1, 8000, 8, std::string("\x00\x80\xFF", 3)));
    REQUIRE(a.has_value());
    CHECK(a->sample_rate == 8000);
    REQUIRE(a->samples.size() == 3);
    CHECK_THAT(a->samples[0], WithinAbs(-1.0, 1e-6));
    CHECK_THAT(a->samples[1], WithinAbs(0.0, 1e-6));
    CHECK_THAT(a->samples[2], WithinAbs(127.0 / 128.0, 1e-6));
  }
  SECTION("16-bit") {
    std::string d;
    put16(d, 0x8000);  // -32768
    put16(d, 0x4000);  // 16384
    put16(d, 0x7FFF);
    const auto a = decode_wav(raw_wav(1, 1, 44100, 16, d));
    REQUIRE(a.has_value());
    CHECK_THAT(a->samples[0], WithinAbs(-1.0, 1e-9));
    CHECK_THAT(a->samples[1], WithinAbs(0.5, 1e-9));
    CHECK_THAT(a->samples[2], WithinAbs(32767.0 / 32768.0, 1e-9));
  }
  SECTION("24-bit, with sign extension") {
    std::string d;
    d += std::string("\x00\x00\x80", 3);  // -8388608
    d += std::string("\x00\x00\x40", 3);  // +4194304
    const auto a = decode_wav(raw_wav(1, 1, 44100, 24, d));
    REQUIRE(a.has_value());
    CHECK_THAT(a->samples[0], WithinAbs(-1.0, 1e-9));
    CHECK_THAT(a->samples[1], WithinAbs(0.5, 1e-9));
  }
  SECTION("32-bit integer") {
    std::string d;
    put32(d, 0x80000000U);
    put32(d, 0x40000000U);
    const auto a = decode_wav(raw_wav(1, 1, 44100, 32, d));
    REQUIRE(a.has_value());
    CHECK_THAT(a->samples[0], WithinAbs(-1.0, 1e-9));
    CHECK_THAT(a->samples[1], WithinAbs(0.5, 1e-9));
  }
  SECTION("32-bit float, with NaN and infinity neutralized") {
    std::string d;
    const float vals[] = {0.25F, std::nanf(""), INFINITY};
    for (const float v : vals) {
      unsigned raw;
      std::memcpy(&raw, &v, 4);
      put32(d, raw);
    }
    const auto a = decode_wav(raw_wav(3, 1, 44100, 32, d));
    REQUIRE(a.has_value());
    CHECK(a->samples[0] == 0.25F);
    CHECK(a->samples[1] == 0.0F);
    CHECK(a->samples[2] == 0.0F);
  }
  SECTION("64-bit float") {
    std::string d;
    const double v = -0.75;
    std::uint64_t raw;
    std::memcpy(&raw, &v, 8);
    put32(d, static_cast<unsigned>(raw & 0xFFFFFFFFU));
    put32(d, static_cast<unsigned>(raw >> 32));
    const auto a = decode_wav(raw_wav(3, 1, 44100, 64, d));
    REQUIRE(a.has_value());
    CHECK(a->samples[0] == -0.75F);
  }
  SECTION("stereo is interleaved") {
    std::string d;
    for (const unsigned s : {0x1000U, 0x2000U, 0x3000U, 0x4000U}) put16(d, s);
    const auto a = decode_wav(raw_wav(1, 2, 44100, 16, d));
    REQUIRE(a.has_value());
    CHECK(a->channels == 2);
    CHECK(a->frames() == 2);
    CHECK_THAT(a->samples[1], WithinAbs(8192.0 / 32768.0, 1e-9));
  }
  SECTION("chunks before data, including an odd-sized one with its pad byte") {
    std::string w = raw_wav(1, 1, 44100, 16, std::string("\x00\x40", 2));
    const std::string list = std::string("LIST") + std::string("\x03\x00\x00\x00", 4) + "abc" + std::string(1, '\0');
    w.insert(12 + 8 + 16, list);
    const auto a = decode_wav(w);
    REQUIRE(a.has_value());
    CHECK_THAT(a->samples.at(0), WithinAbs(0.5, 1e-9));
  }
}

TEST_CASE("wav: truncated and streaming files", "[audio][wav]") {
  std::string d;
  for (int i = 0; i < 10; ++i) put16(d, 0x1000);
  auto w = raw_wav(1, 1, 44100, 16, d);
  SECTION("a data chunk longer than the file") {
    w.resize(w.size() - 8);  // 4 samples missing
    const auto a = decode_wav(w);
    REQUIRE(a.has_value());
    CHECK(a->truncated);
    CHECK(a->frames() == 6);
  }
  SECTION("a partial last frame is dropped") {
    w.resize(w.size() - 1);
    const auto a = decode_wav(w);
    REQUIRE(a.has_value());
    CHECK(a->frames() == 9);
  }
  SECTION("a streaming size of 0xFFFFFFFF reads to the end") {
    const auto a = decode_wav(raw_wav(1, 1, 44100, 16, d, false));
    REQUIRE(a.has_value());
    CHECK(a->truncated);
    CHECK(a->frames() == 10);
  }
  SECTION("an intact file is not marked truncated") {
    CHECK_FALSE(decode_wav(w)->truncated);
  }
}

TEST_CASE("wav: malformed files are errors, not crashes", "[audio][wav]") {
  const std::string ok = raw_wav(1, 1, 44100, 16, std::string(8, '\x10'));
  CHECK_FALSE(decode_wav("").has_value());
  CHECK_FALSE(decode_wav("RIFF").has_value());
  CHECK_FALSE(decode_wav("not a wav file at all, just text").has_value());
  CHECK_FALSE(decode_wav(raw_wav(2, 1, 44100, 4, "xx")).has_value());          // ADPCM
  CHECK_FALSE(decode_wav(raw_wav(1, 0, 44100, 16, "xxxx")).has_value());       // no channels
  CHECK_FALSE(decode_wav(raw_wav(1, 9, 44100, 16, "xxxx")).has_value());       // too many
  CHECK_FALSE(decode_wav(raw_wav(1, 1, 0, 16, "xxxx")).has_value());           // rate 0
  CHECK_FALSE(decode_wav(raw_wav(1, 1, 44100, 12, "xxxx")).has_value());       // odd bit depth
  CHECK_FALSE(decode_wav(raw_wav(3, 1, 44100, 16, "xxxx")).has_value());       // 16-bit float
  CHECK(decode_wav(ok).has_value());
  // header only, no data chunk
  CHECK_FALSE(decode_wav(ok.substr(0, 36)).has_value());
  // a data chunk before the fmt chunk
  std::string swapped = "RIFF\x24\x00\x00\x00WAVEdata\x00\x00\x00\x00";
  CHECK_FALSE(decode_wav(swapped).has_value());
  // every prefix of a valid file is handled
  for (std::size_t n = 0; n < ok.size(); ++n) (void)decode_wav(std::string_view(ok).substr(0, n));
  // and single-byte corruption never crashes
  for (std::size_t i = 0; i < ok.size(); ++i) {
    for (const char c : {'\x00', '\xFF', '\x7F'}) {
      std::string m = ok;
      m[i] = c;
      (void)decode_wav(m);
    }
  }
}

TEST_CASE("wav: encoding round trips", "[audio][wav]") {
  AudioBuffer a;
  a.sample_rate = 48000;
  a.channels = 2;
  for (int i = 0; i < 200; ++i) {
    a.samples.push_back(std::sin(static_cast<float>(i) * 0.1F) * 0.8F);
    a.samples.push_back(std::cos(static_cast<float>(i) * 0.07F) * 0.6F);
  }
  SECTION("float32 is exact") {
    const auto b = decode_wav(*encode_wav(a, WavSampleFormat::Float32));
    REQUIRE(b.has_value());
    CHECK(b->samples == a.samples);
    CHECK(b->sample_rate == 48000);
    CHECK(b->channels == 2);
  }
  SECTION("PCM 16 and 24 are within one quantization step") {
    const auto p16 = decode_wav(*encode_wav(a, WavSampleFormat::Pcm16));
    const auto p24 = decode_wav(*encode_wav(a, WavSampleFormat::Pcm24));
    REQUIRE(p16.has_value());
    REQUIRE(p24.has_value());
    for (std::size_t i = 0; i < a.samples.size(); ++i) {
      CHECK_THAT(p16->samples[i], WithinAbs(a.samples[i], 0.5 / 32768.0 + 1e-7));  // half a step
      CHECK_THAT(p24->samples[i], WithinAbs(a.samples[i], 0.5 / 8388608.0 + 1e-7));
    }
  }
  SECTION("decode then encode then decode is exactly lossless for 16-bit audio") {
    std::string d;
    for (unsigned v = 0; v < 65536; v += 97) put16(d, v);
    const auto orig = decode_wav(raw_wav(1, 1, 44100, 16, d));
    REQUIRE(orig.has_value());
    const auto again = decode_wav(*encode_wav(*orig, WavSampleFormat::Pcm16));
    CHECK(again->samples == orig->samples);
  }
  SECTION("16-bit values from a decoded file survive float32 caching exactly") {
    std::string d;
    for (unsigned v = 0; v < 65536; v += 257) put16(d, v);
    const auto orig = decode_wav(raw_wav(1, 1, 44100, 16, d));
    REQUIRE(orig.has_value());
    const auto cached = decode_wav(*encode_wav(*orig, WavSampleFormat::Float32));
    CHECK(cached->samples == orig->samples);
  }
  SECTION("more than two channels use the extensible format") {
    AudioBuffer c;
    c.channels = 3;
    c.samples = {0.1F, 0.2F, 0.3F, -0.1F, -0.2F, -0.3F};
    const auto b = decode_wav(*encode_wav(c, WavSampleFormat::Float32));
    REQUIRE(b.has_value());
    CHECK(b->channels == 3);
    CHECK(b->samples == c.samples);
  }
  SECTION("clamping and NaN") {
    AudioBuffer c;
    c.samples = {2.0F, -3.0F, std::nanf("")};
    const auto b = decode_wav(*encode_wav(c, WavSampleFormat::Pcm16));
    REQUIRE(b.has_value());
    CHECK_THAT(b->samples[0], WithinAbs(32767.0 / 32768.0, 1e-9));  // +full scale is the largest positive value
    CHECK_THAT(b->samples[1], WithinAbs(-1.0, 1e-9));
    CHECK(b->samples[2] == 0.0F);
  }
  SECTION("invalid buffers") {
    AudioBuffer c;
    c.channels = 0;
    CHECK_FALSE(encode_wav(c, WavSampleFormat::Pcm16).has_value());
    c.channels = 9;
    CHECK_FALSE(encode_wav(c, WavSampleFormat::Pcm16).has_value());
    c.channels = 1;
    c.sample_rate = 0;
    CHECK_FALSE(encode_wav(c, WavSampleFormat::Pcm16).has_value());
  }
}

TEST_CASE("wav: files are written atomically", "[audio][wav]") {
  TempDir d;
  const auto path = d.path / "sub" / "dir" / "x.wav";
  CHECK(write_wav_file(path, constant(0.5F, 100), WavSampleFormat::Pcm16).has_value());
  CHECK(fs::exists(path));
  CHECK_FALSE(fs::exists(fs::path(path.string() + ".tmp")));
  CHECK(read_wav_file(path)->frames() == 100);
  CHECK(write_wav_file(path, constant(0.5F, 7), WavSampleFormat::Pcm16).has_value());  // overwrite
  CHECK(read_wav_file(path)->frames() == 7);
  CHECK_FALSE(read_wav_file(d.path / "nope.wav").has_value());
}

TEST_CASE("tone resampler: pitch, length and behaviour", "[audio][tone]") {
  TempDir d;
  ToneResampler tone;
  ResamplerRequest r;
  r.output_wav = d.path / "o.wav";
  r.length_ms = 500;
  r.consonant_ms = 40;
  r.volume = 100;
  SECTION("the pitch is right") {
    for (const int midi : {57, 60, 69, 72}) {
      r.midi_note = midi;
      REQUIRE(tone.resample(r).has_value());
      std::ifstream in(r.output_wav, std::ios::binary);
      const std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
      const auto info = analyze_wav(bytes);
      REQUIRE(info.has_value());
      REQUIRE(info->f0_hz.has_value());
      INFO("midi " << midi);
      CHECK_THAT(*info->f0_hz, WithinAbs(midi_to_hz(midi), midi_to_hz(midi) * 0.01));
    }
  }
  SECTION("slightly more audio than requested, like real resamplers") {
    r.midi_note = 60;
    REQUIRE(tone.resample(r).has_value());
    const auto a = read_wav_file(r.output_wav);
    REQUIRE(a.has_value());
    CHECK_THAT(a->duration_s() * 1000.0, WithinAbs(522.0, 0.1));
    CHECK(a->sample_rate == 44100);
    CHECK(a->channels == 1);
  }
  SECTION("a linear attack over the consonant, then full level") {
    r.midi_note = 69;
    REQUIRE(tone.resample(r).has_value());
    const auto a = read_wav_file(r.output_wav);
    float early = 0, late = 0;
    for (std::size_t i = 0; i < 200; ++i) early = std::max(early, std::fabs(a->samples[i]));
    for (std::size_t i = 8000; i < 8400; ++i) late = std::max(late, std::fabs(a->samples[i]));
    CHECK(early < 0.15F);
    CHECK(late > 0.45F);
  }
  SECTION("volume scales the level") {
    r.midi_note = 69;
    r.volume = 50;
    REQUIRE(tone.resample(r).has_value());
    const auto a = read_wav_file(r.output_wav);
    float peak = 0;
    for (const float v : a->samples) peak = std::max(peak, std::fabs(v));
    CHECK_THAT(peak, WithinAbs(0.25, 0.01));
  }
  SECTION("it is deterministic") {
    r.midi_note = 64;
    REQUIRE(tone.resample(r).has_value());
    const auto a = read_wav_file(r.output_wav);
    REQUIRE(tone.resample(r).has_value());
    CHECK(read_wav_file(r.output_wav)->samples == a->samples);
  }
  SECTION("bad requests and cancellation") {
    auto bad = r;
    bad.length_ms = 0;
    CHECK(tone.resample(bad).error().kind == RenderError::Kind::InvalidRequest);
    bad = r;
    bad.midi_note = 200;
    CHECK(tone.resample(bad).error().kind == RenderError::Kind::InvalidRequest);
    bad = r;
    bad.output_wav.clear();
    CHECK(tone.resample(bad).error().kind == RenderError::Kind::InvalidRequest);
    std::stop_source src;
    src.request_stop();
    CHECK(tone.resample(r, src.get_token()).error().kind == RenderError::Kind::Cancelled);
  }
  CHECK(tone.capabilities().in_process);
  CHECK(tone.capabilities().name == "tone");
}

TEST_CASE("mixer: placement is sample-accurate and trimmed to the audible length", "[audio][mix]") {
  const auto src = share(constant(1.0F, 10000));  // longer than what is used
  const MixSegment s = seg(0.5, 0.1, src);
  const auto m = mix(std::vector{s});
  REQUIRE(m.audio.frames() > 26460);
  CHECK(m.pre_roll_s == 0.0);
  CHECK(m.audio.samples[22049] == 0.0F);   // 0.5 s * 44100 = 22050
  CHECK(m.audio.samples[22050] == 1.0F);
  CHECK(m.audio.samples[22050 + 4409] == 1.0F);
  CHECK(m.audio.samples[22050 + 4410] == 0.0F);  // audible_s = 0.1 s = 4410 frames; the rest is dropped
  CHECK(m.diagnostics.empty());
  CHECK_THAT(m.peak, WithinAbs(1.0, 1e-9));
}

TEST_CASE("mixer: linear fades", "[audio][mix]") {
  const auto src = share(constant(1.0F, 4410));
  const auto m = mix(std::vector{seg(0, 0.1, src, 0.01, 0.02)});
  CHECK(m.audio.samples[0] == 0.0F);
  CHECK_THAT(m.audio.samples[220], WithinAbs(220.0 / 441.0, 1e-6));  // i / N through a 441-frame fade-in
  CHECK(m.audio.samples[441] == 1.0F);
  CHECK(m.audio.samples[3000] == 1.0F);
  // the fade-out covers the last 882 frames and ends at the audible end
  CHECK_THAT(m.audio.samples[4410 - 882], WithinAbs(1.0, 1e-9));
  CHECK_THAT(m.audio.samples[4410 - 441], WithinAbs(0.5, 2e-3));
  CHECK(m.audio.samples[4409] < 0.01F);
}

TEST_CASE("mixer: a crossfade between steady signals stays steady", "[audio][mix]") {
  const auto src = share(constant(1.0F, 8820));
  // A fades out over 20 ms while B fades in over the same 20 ms, exactly as the planner arranges.
  const MixSegment a = seg(0.0, 0.1, src, 0, 0.02, "A");
  const MixSegment b = seg(0.08, 0.1, src, 0.02, 0, "B");
  const auto m = mix(std::vector{a, b});
  const auto from = static_cast<std::size_t>(0.08 * 44100);
  const auto to = static_cast<std::size_t>(0.10 * 44100);
  for (std::size_t i = from; i < to; ++i) CHECK_THAT(m.audio.samples[i], WithinAbs(1.0, 1e-5));
  CHECK(m.audio.samples[from - 10] == 1.0F);
  CHECK(m.audio.samples[to + 10] == 1.0F);
  CHECK_THAT(m.peak, WithinAbs(1.0, 1e-5));
  CHECK(m.diagnostics.empty());
}

TEST_CASE("mixer: pre-roll", "[audio][mix]") {
  const auto src = share(constant(1.0F, 4410));
  const auto m = mix(std::vector{seg(-0.05, 0.1, src), seg(0.2, 0.05, src)});
  CHECK_THAT(m.pre_roll_s, WithinAbs(0.05, 1e-12));
  CHECK(m.audio.samples[0] == 1.0F);  // the first segment starts at the very beginning of the buffer
  // time zero is at frame 2205; the second segment (start 0.2 s) is at 2205 + 8820
  CHECK(m.audio.samples[2205 + 8819] == 0.0F);
  CHECK(m.audio.samples[2205 + 8820] == 1.0F);
}

TEST_CASE("mixer: gain, clipping and short sources", "[audio][mix]") {
  const auto src = share(constant(0.8F, 4410));
  SECTION("overlapping signals can clip, and it is reported") {
    const auto m = mix(std::vector{seg(0, 0.1, src), seg(0, 0.1, src)});
    CHECK_THAT(m.peak, WithinAbs(1.6, 1e-5));
    REQUIRE(m.diagnostics.size() == 1);
    CHECK(m.diagnostics[0].code == "mix.clipping");
  }
  SECTION("gain in dB") {
    MixOptions o;
    o.gain_db = -6.0206;
    const auto m = mix(std::vector{seg(0, 0.1, src), seg(0, 0.1, src)}, o);
    CHECK_THAT(m.peak, WithinAbs(0.8, 1e-3));
    CHECK(m.diagnostics.empty());
  }
  SECTION("a source shorter than planned leaves silence and says so") {
    const auto m = mix(std::vector{seg(0, 0.2, src, 0, 0, "あ")});
    REQUIRE(m.diagnostics.size() == 1);
    CHECK(m.diagnostics[0].code == "mix.segment-short");
    CHECK(m.diagnostics[0].message.find("あ") != std::string::npos);
    CHECK(m.audio.samples[4409] == 0.8F);
    CHECK(m.audio.samples[4410] == 0.0F);
  }
}

TEST_CASE("mixer: conversions", "[audio][mix]") {
  SECTION("mono to stereo duplicates, stereo to mono averages") {
    MixOptions st;
    st.channels = 2;
    const auto m = mix(std::vector{seg(0, 0.01, share(constant(0.5F, 441)))}, st);
    CHECK(m.audio.channels == 2);
    CHECK(m.audio.samples[0] == 0.5F);
    CHECK(m.audio.samples[1] == 0.5F);
    AudioBuffer s;
    s.channels = 2;
    s.samples = {1.0F, 0.0F, 0.5F, 0.5F};
    const auto mono = convert_audio(s, 44100, 1);
    CHECK(mono.samples == std::vector<float>{0.5F, 0.5F});
  }
  SECTION("sample rate conversion changes the length, not the content") {
    const auto up = convert_audio(constant(0.25F, 22050, 22050), 44100, 1);
    CHECK(up.frames() == 44100);
    CHECK(up.sample_rate == 44100);
    for (const std::size_t i : {0U, 100U, 30000U, 44099U}) CHECK(up.samples[i] == 0.25F);
    const auto down = convert_audio(constant(0.25F, 48000, 48000), 44100, 1);
    CHECK(down.frames() == 44100);
  }
  SECTION("a ramp stays a ramp") {
    AudioBuffer ramp;
    ramp.sample_rate = 100;
    for (int i = 0; i < 100; ++i) ramp.samples.push_back(static_cast<float>(i) / 100.0F);
    const auto up = convert_audio(ramp, 200, 1);
    for (std::size_t i = 0; i + 2 < up.samples.size(); ++i) CHECK_THAT(up.samples[i], WithinAbs(static_cast<double>(i) / 200.0, 1e-6));
  }
  SECTION("a segment at another rate is placed by time, not by frame") {
    const auto m = mix(std::vector{seg(0.5, 0.1, share(constant(1.0F, 4800, 48000)))});
    CHECK(m.audio.samples[22049] == 0.0F);
    CHECK(m.audio.samples[22050] == 1.0F);
  }
}

TEST_CASE("mixer: nothing to mix", "[audio][mix]") {
  CHECK(mix({}).audio.frames() == 0);
  CHECK(mix(std::vector{seg(0, 0.1, nullptr)}).audio.frames() == 0);
  CHECK(mix(std::vector{seg(0, 0.0, share(constant(1.0F, 10)))}).audio.frames() == 0);
  CHECK(mix(std::vector{seg(0, -1.0, share(constant(1.0F, 10)))}).audio.frames() == 0);
}

TEST_CASE("mixer: arbitrary segments never read or write out of range", "[audio][mix]") {
  std::uint64_t state = 0xABCDEF0123456789ULL;
  auto next = [&] {
    state = state * 6364136223846793005ULL + 1442695040888963407ULL;
    return static_cast<std::uint32_t>(state >> 33);
  };
  for (int round = 0; round < 500; ++round) {
    std::vector<MixSegment> segs;
    const auto n = next() % 6;
    for (std::uint32_t i = 0; i < n; ++i) {
      const double start = (static_cast<double>(next() % 2000) - 500.0) / 1000.0;
      const double audible = static_cast<double>(next() % 500) / 1000.0;
      segs.push_back(seg(start, audible, share(constant(0.3F, next() % 30000, next() % 2 ? 22050 : 44100, static_cast<std::uint16_t>(1 + next() % 2))),
                         static_cast<double>(next() % 100) / 1000.0, static_cast<double>(next() % 100) / 1000.0));
    }
    MixOptions o;
    o.channels = static_cast<std::uint16_t>(1 + next() % 2);
    const auto m = mix(segs, o);
    INFO("round " << round);
    CHECK(m.pre_roll_s >= 0);
    bool all_finite = true;
    for (const float v : m.audio.samples) all_finite = all_finite && std::isfinite(v);
    CHECK(all_finite);
  }
}

TEST_CASE("mixer: a segment's gain scales only that segment", "[mix][gain]") {
  auto audio = std::make_shared<AudioBuffer>();
  audio->sample_rate = 1000;
  audio->channels = 1;
  audio->samples.assign(100, 0.5F);
  std::vector<MixSegment> parts(2);
  parts[0].audible_s = parts[1].audible_s = 0.1;
  parts[0].audio = parts[1].audio = audio;
  parts[1].start_s = 0.1;
  parts[1].gain = 0.5;
  MixOptions options;
  options.sample_rate = 1000;
  const auto m = mix(parts, options);
  CHECK(m.audio.samples[50] == 0.5F);
  CHECK(m.audio.samples[150] == 0.25F);
}

TEST_CASE("mix: pan turns the far side down and leaves the centre alone", "[mix]") {
  auto audio = std::make_shared<lvce::render::AudioBuffer>();
  audio->sample_rate = 1000;
  audio->channels = 1;
  audio->samples.assign(10, 0.5F);
  lvce::render::MixSegment s;
  s.audible_s = 0.01;
  s.audio = audio;
  lvce::render::MixOptions o;
  o.sample_rate = 1000;
  o.channels = 2;
  const auto sides = [&](double pan) {
    s.pan = pan;
    const std::vector<lvce::render::MixSegment> one{s};
    const auto r = lvce::render::mix(one, o);
    return std::pair{r.audio.samples[0], r.audio.samples[1]};
  };
  CHECK(sides(0.0) == std::pair{0.5F, 0.5F});
  CHECK(sides(-1.0) == std::pair{0.5F, 0.0F});
  CHECK(sides(1.0) == std::pair{0.0F, 0.5F});
  CHECK(sides(0.5) == std::pair{0.25F, 0.5F});
}
