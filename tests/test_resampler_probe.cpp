#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <lvce/render/resampler_probe.hpp>
#include <lvce/render/wav.hpp>
#include <set>

using namespace lvce::render;
using Catch::Approx;
namespace fs = std::filesystem;
using namespace std::chrono_literals;

namespace {

constexpr double kPi = 3.14159265358979323846;

void put16(std::string& s, std::uint32_t v) {
  s += static_cast<char>(v & 0xFF);
  s += static_cast<char>((v >> 8) & 0xFF);
}
void put32(std::string& s, std::uint32_t v) {
  put16(s, v & 0xFFFF);
  put16(s, v >> 16);
}

struct WavSpec {
  std::uint32_t rate = 44100;
  std::uint16_t channels = 1;
  std::uint16_t bits = 16;
  bool is_float = false;
  bool extensible = false;
  bool odd_chunk_first = false;     // an odd-sized chunk before "data" (needs a pad byte)
  std::size_t claim_extra = 0;      // data chunk claims this many bytes more than present
};

// `samples` are interleaved, full scale = +/-1.0.
std::string make_wav(const WavSpec& s, const std::vector<double>& samples) {
  std::string data;
  for (const double v : samples) {
    if (s.is_float) {
      const float f = static_cast<float>(v);
      data.append(reinterpret_cast<const char*>(&f), 4);
    } else if (s.bits == 16) {
      put16(data, static_cast<std::uint32_t>(static_cast<std::uint16_t>(static_cast<std::int16_t>(std::lround(v * 32767.0)))));
    } else if (s.bits == 24) {
      const auto i = static_cast<std::int32_t>(std::lround(v * 8388607.0));
      data += static_cast<char>(i & 0xFF);
      data += static_cast<char>((i >> 8) & 0xFF);
      data += static_cast<char>((i >> 16) & 0xFF);
    } else if (s.bits == 32) {
      put32(data, static_cast<std::uint32_t>(static_cast<std::int32_t>(std::llround(v * 2147483647.0))));
    } else {
      data += static_cast<char>(128 + static_cast<int>(v * 127));  // 8-bit
    }
  }
  std::string fmt;
  const std::uint32_t tag = s.is_float ? 3 : 1;
  put16(fmt, s.extensible ? 0xFFFE : tag);
  put16(fmt, s.channels);
  put32(fmt, s.rate);
  put32(fmt, s.rate * s.channels * (s.bits / 8U));
  put16(fmt, static_cast<std::uint32_t>(s.channels * (s.bits / 8U)));
  put16(fmt, s.bits);
  if (s.extensible) {
    put16(fmt, 22);
    put16(fmt, s.bits);
    put32(fmt, 0);
    put16(fmt, tag);  // sub-format GUID starts with the format tag
    fmt += std::string("\x00\x00\x00\x00\x10\x00\x80\x00\x00\xAA\x00\x38\x9B\x71", 14);
  }
  std::string body = "WAVE";
  body += "fmt ";
  put32(body, static_cast<std::uint32_t>(fmt.size()));
  body += fmt;
  if (s.odd_chunk_first) {
    body += "LIST";
    put32(body, 3);
    body += std::string("abc") + '\0';  // 3 bytes + 1 pad
  }
  body += "data";
  put32(body, static_cast<std::uint32_t>(data.size() + s.claim_extra));
  body += data;
  std::string out = "RIFF";
  put32(out, static_cast<std::uint32_t>(body.size()));
  return out + body;
}

std::vector<double> sine(double hz, double rate, double seconds, double amp = 0.5, int channels = 1) {
  std::vector<double> v;
  const auto n = static_cast<std::size_t>(rate * seconds);
  for (std::size_t i = 0; i < n; ++i) {
    const double x = amp * std::sin(2 * kPi * hz * static_cast<double>(i) / rate);
    for (int c = 0; c < channels; ++c) v.push_back(c == 0 ? x : 0.1 * x);
  }
  return v;
}

bool has(const std::string& s, const char* part) { return s.find(part) != std::string::npos; }

}  // namespace

TEST_CASE("midi_to_hz", "[wav]") {
  CHECK(midi_to_hz(69) == Approx(440.0));
  CHECK(midi_to_hz(60) == Approx(261.6256).epsilon(1e-6));
  CHECK(midi_to_hz(57) == Approx(220.0));
}

TEST_CASE("wav: basic measurements", "[wav]") {
  const auto info = analyze_wav(make_wav({}, sine(440.0, 44100, 0.5, 0.5)));
  REQUIRE(info.has_value());
  CHECK(info->sample_rate == 44100);
  CHECK(info->channels == 1);
  CHECK(info->bits_per_sample == 16);
  CHECK(info->frames == 22050);
  CHECK(info->duration_ms == Approx(500.0));
  CHECK(info->peak == Approx(0.5).epsilon(0.001));
  CHECK(info->rms == Approx(0.5 / std::sqrt(2.0)).epsilon(0.01));
  REQUIRE(info->f0_hz.has_value());
  CHECK(*info->f0_hz == Approx(440.0).epsilon(0.005));
  CHECK_FALSE(info->data_truncated);
}

TEST_CASE("wav: pitch estimate across the vocal range and sample rates", "[wav]") {
  for (const double rate : {22050.0, 44100.0, 48000.0}) {
    for (const double hz : {80.0, 130.8, 261.6, 440.0, 523.3, 880.0}) {
      INFO(rate << " Hz sample rate, " << hz << " Hz tone");
      const auto info = analyze_wav(make_wav({static_cast<std::uint32_t>(rate)}, sine(hz, rate, 0.6)));
      REQUIRE(info.has_value());
      REQUIRE(info->f0_hz.has_value());
      CHECK(*info->f0_hz == Approx(hz).epsilon(0.01));
    }
  }
}

TEST_CASE("wav: a strong second harmonic does not fool the estimate", "[wav]") {
  std::vector<double> v;
  for (std::size_t i = 0; i < 26460; ++i) {
    const double t = static_cast<double>(i) / 44100.0;
    v.push_back(0.3 * std::sin(2 * kPi * 200 * t) + 0.35 * std::sin(2 * kPi * 400 * t) + 0.15 * std::sin(2 * kPi * 600 * t));
  }
  const auto info = analyze_wav(make_wav({}, v));
  REQUIRE(info->f0_hz.has_value());
  CHECK(*info->f0_hz == Approx(200.0).epsilon(0.01));
}

TEST_CASE("wav: silence, noise and too-short signals have no pitch", "[wav]") {
  const auto silent = analyze_wav(make_wav({}, std::vector<double>(22050, 0.0)));
  REQUIRE(silent.has_value());
  CHECK(silent->peak == 0.0);
  CHECK_FALSE(silent->f0_hz.has_value());

  std::vector<double> noise;
  std::uint32_t state = 12345;
  for (int i = 0; i < 22050; ++i) {
    state = state * 1664525u + 1013904223u;
    noise.push_back((static_cast<double>(state >> 8) / 8388608.0 - 1.0) * 0.5);
  }
  const auto n = analyze_wav(make_wav({}, noise));
  REQUIRE(n.has_value());
  CHECK_FALSE(n->f0_hz.has_value());

  const auto brief = analyze_wav(make_wav({}, sine(440.0, 44100, 0.05)));
  REQUIRE(brief.has_value());
  CHECK_FALSE(brief->f0_hz.has_value());
  CHECK(brief->frames == 2205);
}

TEST_CASE("wav: formats", "[wav]") {
  struct Case { const char* name; WavSpec spec; };
  WavSpec p24; p24.bits = 24;
  WavSpec p32; p32.bits = 32;
  WavSpec fl; fl.bits = 32; fl.is_float = true;
  WavSpec ext; ext.extensible = true;
  WavSpec ext24; ext24.extensible = true; ext24.bits = 24;
  for (const Case& c : {Case{"24-bit PCM", p24}, Case{"32-bit PCM", p32}, Case{"32-bit float", fl},
                        Case{"extensible 16-bit", ext}, Case{"extensible 24-bit", ext24}}) {
    INFO(c.name);
    const auto info = analyze_wav(make_wav(c.spec, sine(330.0, 44100, 0.5, 0.4)));
    REQUIRE(info.has_value());
    CHECK(info->bits_per_sample == c.spec.bits);
    CHECK(info->is_float == c.spec.is_float);
    CHECK(info->peak == Approx(0.4).epsilon(0.002));
    REQUIRE(info->f0_hz.has_value());
    CHECK(*info->f0_hz == Approx(330.0).epsilon(0.01));
  }
}

TEST_CASE("wav: stereo uses the first channel for pitch and all channels for level", "[wav]") {
  WavSpec st;
  st.channels = 2;
  const auto info = analyze_wav(make_wav(st, sine(261.6, 44100, 0.5, 0.5, 2)));
  REQUIRE(info.has_value());
  CHECK(info->channels == 2);
  CHECK(info->frames == 22050);
  CHECK(info->peak == Approx(0.5).epsilon(0.001));
  REQUIRE(info->f0_hz.has_value());
  CHECK(*info->f0_hz == Approx(261.6).epsilon(0.01));
}

TEST_CASE("wav: chunk handling", "[wav]") {
  WavSpec odd;
  odd.odd_chunk_first = true;  // an odd-sized LIST chunk, padded, before the data
  const auto info = analyze_wav(make_wav(odd, sine(440.0, 44100, 0.3)));
  REQUIRE(info.has_value());
  CHECK(info->frames == 13230);

  WavSpec trunc;
  trunc.claim_extra = 1000;  // streaming writers leave sizes that overstate the data
  const auto t = analyze_wav(make_wav(trunc, sine(440.0, 44100, 0.3)));
  REQUIRE(t.has_value());
  CHECK(t->data_truncated);
  CHECK(t->frames == 13230);
}

TEST_CASE("wav: invalid files are rejected with a reason", "[wav]") {
  CHECK_FALSE(analyze_wav("").has_value());
  CHECK(has(analyze_wav("this is plainly not a wav file").error(), "RIFF"));
  auto good = make_wav({}, sine(440.0, 44100, 0.1));
  auto no_data = good.substr(0, 12 + 8 + 16);  // header and fmt only
  CHECK(has(analyze_wav(no_data).error(), "data"));
  auto no_fmt = std::string("RIFF\x04\x00\x00\x00WAVE", 12);
  CHECK(has(analyze_wav(no_fmt).error(), "fmt"));

  WavSpec eight; eight.bits = 8;
  CHECK(has(analyze_wav(make_wav(eight, sine(440.0, 44100, 0.1))).error(), "unsupported"));
  WavSpec zero_ch; zero_ch.channels = 0;
  CHECK_FALSE(analyze_wav(make_wav(zero_ch, {})).has_value());

  WavSpec fl; fl.bits = 32; fl.is_float = true;
  auto nan_wav = make_wav(fl, std::vector<double>(100, 0.1));
  const float nan = std::nanf("");
  std::memcpy(nan_wav.data() + nan_wav.size() - 8, &nan, 4);
  CHECK(has(analyze_wav(nan_wav).error(), "non-finite"));
}

// ---------------------------------------------------------------------------------------------
// The probe, driven by the fake resampler against a synthetic bank.

namespace {

struct TempDir {
  fs::path path;
  TempDir() {
    static int counter = 0;
    path = fs::temp_directory_path() / ("lvce_rp_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) +
                                        "_" + std::to_string(counter++));
    fs::create_directories(path);
  }
  ~TempDir() {
    std::error_code ec;
    fs::remove_all(path, ec);
  }
};

void write(const fs::path& p, const std::string& bytes) {
  fs::create_directories(p.parent_path());
  std::ofstream(p, std::ios::binary) << bytes;
}

// A bank with a kana entry, an "a" entry, and an "a_high" entry reached through prefix.map at C4.
void make_bank(const TempDir& d) {
  write(d.path / "oto.ini",
        "kana.wav=\xE3\x81\x82,10,20,-30,40,5\n"
        "plain.wav=a,100,200,-300,40,5\n"
        "high.wav=a_high,7,8,-9,10,11\n");
  write(d.path / "prefix.map", "C4\t\t_high\n");
  for (const char* name : {"kana.wav", "plain.wav", "high.wav"}) write(d.path / name, "RIFF-sample-data");
}

ResamplerProbeConfig cfg_for(const TempDir& d) {
  ResamplerProbeConfig c;
  c.resampler = LVCE_FAKE_RESAMPLER_PATH;
  c.bank = d.path;
  c.length_ms = 300.0;
  c.timeout = 20s;
  return c;
}

std::set<std::string> listing(const fs::path& root) {
  std::set<std::string> out;
  for (const auto& e : fs::recursive_directory_iterator(root)) out.insert(e.path().filename().string());
  return out;
}

}  // namespace

TEST_CASE("probe: a well-behaved resampler passes", "[probe]") {
  TempDir d;
  make_bank(d);
  const auto before = listing(d.path);
  const auto r = run_resampler_probe(cfg_for(d));
  REQUIRE(r.has_value());
  CHECK(r->ok());
  CHECK(r->problems.empty());
  CHECK(r->notes.empty());
  REQUIRE(r->wav.has_value());
  CHECK(r->wav->frames == 13230);
  CHECK(*r->wav->f0_hz == Approx(261.6).epsilon(0.01));
  CHECK(r->expected_f0_hz == Approx(261.6256).epsilon(1e-5));
  CHECK(listing(d.path) == before);   // the bank itself is never touched
  CHECK_FALSE(fs::exists(r->work_dir));  // a clean pass leaves no work folder
  CHECK(has(r->command_line, "C4"));
  CHECK(r->args.size() == 13);
}

TEST_CASE("probe: default alias is the kana, and OTO values reach the command line", "[probe]") {
  TempDir d;
  make_bank(d);
  const auto r = run_resampler_probe(cfg_for(d));
  REQUIRE(r.has_value());
  CHECK(r->alias == "\xE3\x81\x82");
  CHECK(r->offset_ms == 10);
  CHECK(r->consonant_ms == 20);
  CHECK(r->cutoff_ms == -30);
  CHECK(r->args[5] == "10");   // offset
  CHECK(r->args[7] == "20");   // consonant
  CHECK(r->args[8] == "-30");  // cutoff, negative preserved
}

TEST_CASE("probe: the alias goes through prefix.map for the chosen note", "[probe]") {
  TempDir d;
  make_bank(d);
  auto c = cfg_for(d);
  c.alias = "a";
  c.midi_note = 60;  // C4: prefix.map says "a" -> "a_high"
  auto r = run_resampler_probe(c);
  REQUIRE(r.has_value());
  CHECK(r->alias == "a_high");
  CHECK(r->offset_ms == 7);

  c.midi_note = 62;  // D4 has no entry: the plain alias
  r = run_resampler_probe(c);
  REQUIRE(r.has_value());
  CHECK(r->alias == "a");
  CHECK(r->offset_ms == 100);
  CHECK(r->args[2] == "D4");
}

TEST_CASE("probe: the sample is copied under an ASCII name unless told otherwise", "[probe]") {
  TempDir d, work;
  make_bank(d);
  write(d.path / "kana_wav.frq", "frq-data");  // frequency data sits beside the sample
  fs::rename(d.path / "kana.wav", d.path / "kana.wav");
  auto c = cfg_for(d);
  c.work_dir = work.path / "keep";
  auto r = run_resampler_probe(c);
  REQUIRE(r.has_value());
  CHECK(fs::path(r->args[0]).filename() == "input.wav");
  CHECK(fs::exists(c.work_dir.value() / "input.wav"));
  CHECK(fs::exists(c.work_dir.value() / "input_wav.frq"));  // the .frq followed the sample
  CHECK(fs::exists(r->work_dir));                            // a chosen work folder is kept

  c.ascii_input_name = false;
  c.work_dir = work.path / "keep2";
  r = run_resampler_probe(c);
  REQUIRE(r.has_value());
  CHECK(fs::path(r->args[0]).filename() == "kana.wav");
}

TEST_CASE("probe: tool failures are reported inside the report", "[probe]") {
  TempDir d;
  make_bank(d);
  struct Case { const char* flags; const char* expect; };
  for (const Case& k : {Case{"fail", "exited with code 3"}, Case{"nowrite", "wrote no output file"},
                        Case{"badwav", "not usable audio"}, Case{"silent", "silent"}}) {
    INFO(k.flags);
    auto c = cfg_for(d);
    c.flags = k.flags;
    const auto r = run_resampler_probe(c);
    REQUIRE(r.has_value());
    CHECK_FALSE(r->ok());
    REQUIRE_FALSE(r->problems.empty());
    CHECK(has(r->problems[0], k.expect));
    CHECK(fs::exists(r->work_dir));  // kept for inspection
    std::error_code ec;
    fs::remove_all(r->work_dir, ec);
  }
}

TEST_CASE("probe: stderr of a failing tool is part of the problem text", "[probe]") {
  TempDir d;
  make_bank(d);
  auto c = cfg_for(d);
  c.flags = "fail";
  const auto r = run_resampler_probe(c);
  REQUIRE(r.has_value());
  CHECK(has(r->problems[0], "forced failure"));
  CHECK(r->process.exit_code == 3);
  std::error_code ec;
  fs::remove_all(r->work_dir, ec);
}

TEST_CASE("probe: timeouts and missing executables", "[probe]") {
  TempDir d;
  make_bank(d);
  auto c = cfg_for(d);
  c.flags = "hang";
  c.timeout = 300ms;
  auto r = run_resampler_probe(c);
  REQUIRE(r.has_value());
  CHECK(r->process.status == ProcessStatus::TimedOut);
  CHECK(has(r->problems[0], "did not finish"));
  std::error_code ec;
  fs::remove_all(r->work_dir, ec);

  c = cfg_for(d);
  c.resampler = d.path / "no-such-resampler";
  r = run_resampler_probe(c);
  REQUIRE(r.has_value());
  CHECK(r->process.status == ProcessStatus::FailedToStart);
  CHECK(has(r->problems[0], "could not be started"));
  fs::remove_all(r->work_dir, ec);
}

TEST_CASE("probe: suspicious output is noted, not failed", "[probe]") {
  TempDir d;
  make_bank(d);
  auto c = cfg_for(d);
  c.flags = "short";
  auto r = run_resampler_probe(c);
  REQUIRE(r.has_value());
  CHECK(r->ok());
  REQUIRE(r->notes.size() == 1);
  CHECK(has(r->notes[0], "was requested"));

  c.flags = "octave";
  r = run_resampler_probe(c);
  REQUIRE(r.has_value());
  CHECK(r->ok());
  REQUIRE(r->notes.size() == 1);
  CHECK(has(r->notes[0], "octave high"));
}

TEST_CASE("probe: setup problems are errors, not reports", "[probe]") {
  TempDir d;
  make_bank(d);
  auto c = cfg_for(d);
  c.alias = "no-such-alias";
  const auto missing = run_resampler_probe(c);
  REQUIRE_FALSE(missing.has_value());
  CHECK(has(missing.error(), "no usable sample"));

  c = cfg_for(d);
  c.bank = d.path / "no-such-bank";
  CHECK_FALSE(run_resampler_probe(c).has_value());

  TempDir empty;  // a folder with no oto.ini at all
  c = cfg_for(empty);
  const auto none = run_resampler_probe(c);
  REQUIRE_FALSE(none.has_value());
  CHECK(has(none.error(), "no entry"));

  fs::remove(d.path / "kana.wav");  // default alias exists in oto.ini but its sample is gone
  fs::remove(d.path / "plain.wav");
  fs::remove(d.path / "high.wav");
  CHECK_FALSE(run_resampler_probe(cfg_for(d)).has_value());
}

// Opt-in: a REAL resampler against a REAL installed bank. Neither is part of the repository.
//   LVCE_TEST_RESAMPLER=path\to\resampler.exe  LVCE_TEST_VOICEBANK_TETO=folder
// Optional: LVCE_TEST_RESAMPLER_FLAGS="..." passes flags through unchanged.
TEST_CASE("Real resampler: renders a real sample through the UTAU contract", "[probe][integration]") {
  const char* tool = std::getenv("LVCE_TEST_RESAMPLER");
  const char* bank = std::getenv("LVCE_TEST_VOICEBANK_TETO");
  if (!tool) SKIP("LVCE_TEST_RESAMPLER is not set");
  if (!bank) SKIP("LVCE_TEST_VOICEBANK_TETO is not set");

  struct Scenario { const char* label; int note; double length; std::vector<int> bend; };
  const Scenario scenarios[] = {
      {"C4, flat pitch", 60, 500.0, {0, 0}},
      {"A3, with a pitch bend", 57, 700.0, {0, 20, 40, 20, 0, -20, 0}},
  };
  for (const auto& s : scenarios) {
    ResamplerProbeConfig c;
    c.resampler = fs::path(std::u8string(reinterpret_cast<const char8_t*>(tool), std::strlen(tool)));
    c.bank = fs::path(std::u8string(reinterpret_cast<const char8_t*>(bank), std::strlen(bank)));
    c.midi_note = s.note;
    c.length_ms = s.length;
    c.pitch_bend_cents = s.bend;
    if (const char* fl = std::getenv("LVCE_TEST_RESAMPLER_FLAGS")) c.flags = fl;

    const auto r = run_resampler_probe(c);
    REQUIRE(r.has_value());
    std::string joined;
    for (const auto& p : r->problems) joined += "\n  ! " + p;
    for (const auto& n : r->notes) joined += "\n  - " + n;
    INFO(s.label << "\ncommand: " << r->command_line << "\nstderr: " << r->process.stderr_text << joined);
    CHECK(r->ok());
  }
}
