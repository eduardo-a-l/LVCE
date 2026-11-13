#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <lvce/render/external_tools.hpp>
#include <sstream>
#include <thread>

#include "helpers/wav_io.hpp"

using namespace lvce::render;
using namespace std::chrono_literals;
namespace fs = std::filesystem;

namespace {

struct TempDir {
  fs::path path;
  TempDir() {
    static int counter = 0;
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    path = fs::temp_directory_path() / ("lvce_utau_" + std::to_string(stamp) + "_" + std::to_string(counter++));
    fs::create_directories(path);
  }
  ~TempDir() {
    std::error_code ec;
    fs::remove_all(path, ec);
  }
};

std::vector<std::string> read_lines(const fs::path& p) {
  std::ifstream f(p, std::ios::binary);
  std::vector<std::string> lines;
  for (std::string l; std::getline(f, l);) lines.push_back(l);
  return lines;
}

ExternalToolConfig cfg(const char* exe, std::chrono::milliseconds timeout = 30s) {
  ExternalToolConfig c;
  c.executable = exe;
  c.timeout = timeout;
  return c;
}

ResamplerRequest request(const TempDir& d, const std::string& flags = {}) {
  ResamplerRequest r;
  r.input_wav = d.path / "in.wav";
  r.output_wav = d.path / "out.wav";
  lvce::testing::write_wav(r.input_wav, {44100, {0, 1, 2, 3}});
  r.midi_note = 69;  // A4
  r.flags = flags;
  r.length_ms = 500;
  r.volume = 100;
  return r;
}

}  // namespace

TEST_CASE("utau note names", "[utau]") {
  CHECK(utau_note_name(60) == "C4");
  CHECK(utau_note_name(61) == "C#4");
  CHECK(utau_note_name(69) == "A4");
  CHECK(utau_note_name(0) == "C-1");
  CHECK(utau_note_name(127) == "G9");
  for (int m = 0; m <= 127; ++m) {
    INFO("midi " << m);
    REQUIRE(parse_utau_note_name(utau_note_name(m)) == m);
  }
  CHECK_FALSE(parse_utau_note_name("").has_value());
  CHECK_FALSE(parse_utau_note_name("H4").has_value());
  CHECK_FALSE(parse_utau_note_name("C").has_value());
  CHECK_FALSE(parse_utau_note_name("C#").has_value());
  CHECK_FALSE(parse_utau_note_name("Db4").has_value());  // sharps only
  CHECK_FALSE(parse_utau_note_name("C4x").has_value());
  CHECK_FALSE(parse_utau_note_name("G#9").has_value());  // above MIDI 127
}

TEST_CASE("pitch bend string encoding", "[utau]") {
  const int values[] = {0, 1, 63, 64, -1, -2048, 2047};
  const auto enc = encode_pitch_bend(values);
  REQUIRE(enc.has_value());
  CHECK(*enc == "AAABA/BA//gAf/");
  const auto dec = decode_pitch_bend(*enc);
  REQUIRE(dec.has_value());
  CHECK(*dec == std::vector<int>(std::begin(values), std::end(values)));

  const int too_big[] = {2048};
  CHECK_FALSE(encode_pitch_bend(too_big).has_value());
  const int too_small[] = {-2049};
  CHECK_FALSE(encode_pitch_bend(too_small).has_value());
  CHECK(encode_pitch_bend({}).value().empty());

  CHECK_FALSE(decode_pitch_bend("AAA").has_value());      // odd length
  CHECK_FALSE(decode_pitch_bend("A!").has_value());       // bad character
  CHECK_FALSE(decode_pitch_bend("AA#5#").has_value());    // RLE unsupported, not guessed
}

TEST_CASE("resampler argument layout", "[utau]") {
  ResamplerRequest r;
  r.input_wav = "in.wav";
  r.output_wav = "out.wav";
  r.midi_note = 61;
  r.velocity = 90;
  r.flags = "g-5";
  r.offset_ms = 12.5;
  r.length_ms = 480;
  r.consonant_ms = 60;
  r.cutoff_ms = -100;
  r.volume = 80;
  r.modulation = 3;
  r.tempo_bpm = 132.5;
  r.pitch_bend_cents = {0, 1};
  const auto a = resampler_args(r);
  REQUIRE(a.has_value());
  const std::vector<std::string> expected = {"in.wav", "out.wav", "C#4", "90", "g-5", "12.5", "480",
                                             "60",     "-100",    "80",  "3",  "!132.5", "AAAB"};
  CHECK(*a == expected);
}

TEST_CASE("resampler requests are validated before launch", "[utau]") {
  ResamplerRequest ok;
  ok.input_wav = "a.wav";
  ok.output_wav = "b.wav";
  ok.length_ms = 100;
  REQUIRE(resampler_args(ok).has_value());

  auto bad = ok;
  bad.input_wav.clear();
  CHECK_FALSE(resampler_args(bad).has_value());
  bad = ok;
  bad.length_ms = 0;
  CHECK_FALSE(resampler_args(bad).has_value());
  bad = ok;
  bad.tempo_bpm = 0;
  CHECK_FALSE(resampler_args(bad).has_value());
  bad = ok;
  bad.midi_note = 128;
  CHECK_FALSE(resampler_args(bad).has_value());
  bad = ok;
  bad.volume = std::nan("");
  CHECK_FALSE(resampler_args(bad).has_value());
  bad = ok;
  bad.pitch_bend_cents = {5000};
  CHECK_FALSE(resampler_args(bad).has_value());
}

TEST_CASE("wavtool argument layout", "[utau]") {
  WavtoolRequest r;
  r.output_wav = "out.wav";
  r.input_wav = "seg.wav";
  r.stp_ms = 10;
  r.length_ticks = 480;
  r.tempo_bpm = 120;
  r.overlap_ms = 30;
  r.p1 = 5; r.p2 = 15; r.p3 = 0;
  r.v1 = 0; r.v2 = 100; r.v3 = 100; r.v4 = 0;
  auto a = wavtool_args(r);
  REQUIRE(a.has_value());
  CHECK(*a == std::vector<std::string>{"out.wav", "seg.wav", "10", "480@120+30", "5", "15", "0", "0",
                                       "100", "100", "0"});

  r.overlap_ms = -12.5;
  r.tail = WavtoolEnvelopeTail{7, 1, 2, 50};
  a = wavtool_args(r);
  REQUIRE(a.has_value());
  CHECK(a->size() == 15);
  CHECK((*a)[3] == "480@120-12.5");
  CHECK(std::vector<std::string>(a->begin() + 11, a->end()) ==
        std::vector<std::string>{"7", "1", "2", "50"});

  r.length_ticks = 0;
  CHECK_FALSE(wavtool_args(r).has_value());
}

TEST_CASE("external resampler renders through the fake tool", "[utau][external]") {
  TempDir d;
  ExternalResampler tool(cfg(LVCE_FAKE_RESAMPLER_PATH));
  auto r = request(d);
  r.pitch_bend_cents = {0, 100};
  const auto res = tool.resample(r);
  REQUIRE(res.has_value());

  const auto wav = lvce::testing::read_wav(r.output_wav);
  REQUIRE(wav.has_value());
  CHECK(wav->sample_rate == 44100);
  CHECK(wav->samples.size() == 22050);  // 500 ms at 44.1 kHz
  int crossings = 0;  // upward zero crossings over 0.5 s -> ~220 for 440 Hz
  for (std::size_t i = 1; i < wav->samples.size(); ++i) {
    if (wav->samples[i - 1] < 0 && wav->samples[i] >= 0) ++crossings;
  }
  CHECK(crossings == Catch::Approx(220).margin(2));

  // The tool saw exactly the 13 arguments in the documented order.
  const auto seen = read_lines(r.output_wav.string() + ".args.txt");
  REQUIRE(seen.size() == 13);
  CHECK(seen[2] == "A4");
  CHECK(seen[6] == "500");
  CHECK(seen[11] == "!120");
  CHECK(seen[12] == "AABk");  // 0 then 100 cents
}

TEST_CASE("external resampler reports tool failure with stderr", "[utau][external]") {
  TempDir d;
  ExternalResampler tool(cfg(LVCE_FAKE_RESAMPLER_PATH));
  const auto res = tool.resample(request(d, "fail"));
  REQUIRE_FALSE(res.has_value());
  CHECK(res.error().kind == RenderError::Kind::ToolFailed);
  CHECK(res.error().exit_code == 3);
  CHECK(res.error().stderr_excerpt == "forced failure");
}

TEST_CASE("external resampler detects success without output", "[utau][external]") {
  TempDir d;
  ExternalResampler tool(cfg(LVCE_FAKE_RESAMPLER_PATH));
  auto r = request(d, "nowrite");
  std::ofstream(r.output_wav) << "stale";  // a stale file must not count as a result
  const auto res = tool.resample(r);
  REQUIRE_FALSE(res.has_value());
  CHECK(res.error().kind == RenderError::Kind::OutputMissing);
}

TEST_CASE("external resampler maps a missing input to ToolFailed", "[utau][external]") {
  TempDir d;
  ExternalResampler tool(cfg(LVCE_FAKE_RESAMPLER_PATH));
  auto r = request(d);
  fs::remove(r.input_wav);
  const auto res = tool.resample(r);
  REQUIRE_FALSE(res.has_value());
  CHECK(res.error().kind == RenderError::Kind::ToolFailed);
  CHECK(res.error().exit_code == 2);
}

TEST_CASE("external resampler honors timeout and cancellation", "[utau][external]") {
  TempDir d;
  {
    ExternalResampler tool(cfg(LVCE_FAKE_RESAMPLER_PATH, 200ms));
    const auto res = tool.resample(request(d, "hang"));
    REQUIRE_FALSE(res.has_value());
    CHECK(res.error().kind == RenderError::Kind::TimedOut);
  }
  {
    ExternalResampler tool(cfg(LVCE_FAKE_RESAMPLER_PATH));
    std::stop_source source;
    std::thread canceller([&] {
      std::this_thread::sleep_for(150ms);
      source.request_stop();
    });
    const auto res = tool.resample(request(d, "hang"), source.get_token());
    canceller.join();
    REQUIRE_FALSE(res.has_value());
    CHECK(res.error().kind == RenderError::Kind::Cancelled);
  }
}

TEST_CASE("external resampler reports a missing executable and invalid requests", "[utau][external]") {
  TempDir d;
  ExternalToolConfig missing;
  missing.executable = d.path / "no-such-resampler";
  ExternalResampler tool(missing);
  const auto res = tool.resample(request(d));
  REQUIRE_FALSE(res.has_value());
  CHECK(res.error().kind == RenderError::Kind::NotStarted);

  auto bad = request(d);
  bad.length_ms = -1;
  const auto inv = ExternalResampler(cfg(LVCE_FAKE_RESAMPLER_PATH)).resample(bad);
  REQUIRE_FALSE(inv.has_value());
  CHECK(inv.error().kind == RenderError::Kind::InvalidRequest);
}

TEST_CASE("external tool capabilities do not invent flag support", "[utau]") {
  const auto c = ExternalResampler(cfg(LVCE_FAKE_RESAMPLER_PATH)).capabilities();
  CHECK(c.name == "lvce_fake_resampler");
  CHECK_FALSE(c.in_process);
  CHECK_FALSE(c.supported_flags.has_value());  // unknown, not "none"
}

TEST_CASE("external wavtool appends segments", "[utau][external]") {
  TempDir d;
  const auto seg = d.path / "seg.wav";
  lvce::testing::write_wav(seg, {44100, std::vector<std::int16_t>(4410, 1000)});  // 100 ms
  ExternalWavtool tool(cfg(LVCE_FAKE_WAVTOOL_PATH));

  WavtoolRequest w;
  w.output_wav = d.path / "song.wav";
  w.input_wav = seg;
  w.length_ticks = 480;
  REQUIRE(tool.append(w).has_value());
  w.stp_ms = 50;  // skip the first 50 ms of the second segment
  w.overlap_ms = -10;
  REQUIRE(tool.append(w).has_value());

  const auto out = lvce::testing::read_wav(w.output_wav);
  REQUIRE(out.has_value());
  CHECK(out->samples.size() == 4410 + (4410 - 2205));

  const auto calls = read_lines(w.output_wav.string() + ".args.txt");
  REQUIRE(calls.size() == 2);
  CHECK(calls[0].find("|480@120+0|") != std::string::npos);
  CHECK(calls[1].find("|480@120-10|") != std::string::npos);
}

TEST_CASE("external wavtool reports failure and invalid requests", "[utau][external]") {
  TempDir d;
  ExternalWavtool tool(cfg(LVCE_FAKE_WAVTOOL_PATH));
  WavtoolRequest w;
  w.output_wav = d.path / "song.wav";
  w.input_wav = d.path / "missing.wav";
  w.length_ticks = 480;
  const auto res = tool.append(w);
  REQUIRE_FALSE(res.has_value());
  CHECK(res.error().kind == RenderError::Kind::ToolFailed);
  CHECK(res.error().exit_code == 2);

  w.length_ticks = 0;
  const auto inv = tool.append(w);
  REQUIRE_FALSE(inv.has_value());
  CHECK(inv.error().kind == RenderError::Kind::InvalidRequest);
}
