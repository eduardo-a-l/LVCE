// Runs the real lvce_render executable, the way a user would.
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <chrono>
#include <cstdlib>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include <lvce/render/audio_io.hpp>
#include <lvce/render/process.hpp>

#ifdef LVCE_RENDER_TOOL_PATH

using namespace lvce::render;
using Catch::Matchers::WithinAbs;
namespace fs = std::filesystem;
using namespace std::chrono_literals;

namespace {

struct TempDir {
  fs::path path;
  TempDir() {
    static int counter = 0;
    path = fs::temp_directory_path() /
           ("lvce_rt_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + "_" + std::to_string(counter++));
    fs::create_directories(path);
  }
  ~TempDir() {
    std::error_code ec;
    fs::remove_all(path, ec);
  }
};

std::string utf8(const fs::path& p) {
  const auto u = p.u8string();
  return std::string(u.begin(), u.end());
}

void write(const fs::path& p, const std::string& text) {
  fs::create_directories(p.parent_path());
  std::ofstream(p, std::ios::binary) << text;
}

void make_bank(const fs::path& dir) {
  write(dir / "oto.ini", "a.wav=か,10,50,-20,80,30\nb.wav=さ,10,50,-20,60,20\n");
  write(dir / "a.wav", "RIFFfake");
  write(dir / "b.wav", "RIFFfake");
}

const char* kSong = "tempo 120;\ntrack t { part p { note C4 1/4 \"か\"; note E4 1/4 \"さ\"; rest 1/4; note G4 1/4 \"か\"; } }\n";

ProcessResult run(const std::vector<std::string>& args) {
  ProcessSpec spec;
  spec.executable = LVCE_RENDER_TOOL_PATH;
  spec.args = args;
  spec.timeout = 60s;
  return run_process(spec);
}

}  // namespace

TEST_CASE("lvce_render renders a song to a WAV file", "[tool][render-tool]") {
  TempDir d;
  make_bank(d.path / "bank");
  write(d.path / "song.lvce", kSong);
  const auto out = d.path / "out.wav";
  const std::vector<std::string> base = {utf8(d.path / "song.lvce"), "--bank", utf8(d.path / "bank"), "--out", utf8(out), "--cache", utf8(d.path / "cache")};

  const auto first = run(base);
  REQUIRE(first.succeeded());
  CHECK(first.stdout_text.find("segments: 3 (3 rendered, 0 cached") != std::string::npos);
  const auto audio = read_wav_file(out);
  REQUIRE(audio.has_value());
  CHECK(audio->sample_rate == 44100);
  CHECK(audio->channels == 1);
  CHECK_THAT(audio->duration_s(), WithinAbs(2.0 + 0.080, 0.05));  // four quarters at 120 BPM plus the pre-roll

  SECTION("a second run is served from the cache and writes identical audio") {
    auto again = base;
    again[4] = utf8(d.path / "out2.wav");
    const auto second = run(again);
    REQUIRE(second.succeeded());
    CHECK(second.stdout_text.find("0 rendered, 3 cached") != std::string::npos);
    CHECK(read_wav_file(d.path / "out2.wav")->samples == audio->samples);
  }
  SECTION("--clear-cache forces a re-render") {
    auto again = base;
    again.push_back("--clear-cache");
    const auto second = run(again);
    REQUIRE(second.succeeded());
    CHECK(second.stdout_text.find("3 rendered, 0 cached") != std::string::npos);
  }
  SECTION("output options") {
    auto o = base;
    o[4] = utf8(d.path / "stereo.wav");
    o.insert(o.end(), {"--channels", "2", "--format", "24", "--sample-rate", "48000", "--gain-db", "-6"});
    const auto r = run(o);
    REQUIRE(r.succeeded());
    const auto a = read_wav_file(d.path / "stereo.wav");
    REQUIRE(a.has_value());
    CHECK(a->channels == 2);
    CHECK(a->sample_rate == 48000);
    float peak = 0;
    for (const float v : a->samples) peak = std::max(peak, std::fabs(v));
    CHECK_THAT(peak, WithinAbs(0.25, 0.01));  // the 0.5-amplitude tone at -6 dB
  }
  SECTION("--trim-pre-roll removes the audio before time zero") {
    auto o = base;
    o[4] = utf8(d.path / "trim.wav");
    o.push_back("--trim-pre-roll");
    REQUIRE(run(o).succeeded());
    CHECK_THAT(read_wav_file(d.path / "trim.wav")->duration_s(), WithinAbs(audio->duration_s() - 0.080, 0.002));
  }
  SECTION("--track selects tracks; an unknown one produces nothing and exit code 2") {
    auto o = base;
    o[4] = utf8(d.path / "none.wav");
    o.insert(o.end(), {"--track", "nonexistent"});
    const auto r = run(o);
    CHECK(r.exit_code == 2);
    CHECK_FALSE(fs::exists(d.path / "none.wav"));
  }
}

TEST_CASE("lvce_render works with non-ASCII paths everywhere", "[tool][render-tool]") {
  TempDir d;
  const fs::path folder = d.path / fs::path(std::u8string(u8"曲フォルダ"));
  make_bank(folder / fs::path(std::u8string(u8"音源")));
  write(folder / fs::path(std::u8string(u8"歌.lvce")), kSong);
  const auto out = folder / fs::path(std::u8string(u8"出力.wav"));
  const auto r = run({utf8(folder / fs::path(std::u8string(u8"歌.lvce"))), "--bank", utf8(folder / fs::path(std::u8string(u8"音源"))), "--out", utf8(out), "--cache",
                      utf8(d.path / "cache")});
  REQUIRE(r.succeeded());
  CHECK(read_wav_file(out).has_value());
}

TEST_CASE("lvce_render reports problems clearly", "[tool][render-tool]") {
  TempDir d;
  make_bank(d.path / "bank");
  const std::string bank = utf8(d.path / "bank");
  const std::string out = utf8(d.path / "out.wav");
  const std::string cache = utf8(d.path / "cache");

  SECTION("a song with errors renders nothing and shows file:line:column") {
    write(d.path / "bad.lvce", "tempo 120;\ntrack t { part p { note C4 1/4 \"か\" } }\n");
    const auto r = run({utf8(d.path / "bad.lvce"), "--bank", bank, "--out", out, "--cache", cache});
    CHECK(r.exit_code == 1);
    CHECK(r.stderr_text.find("bad.lvce:2:") != std::string::npos);
    CHECK(r.stderr_text.find("error") != std::string::npos);
    CHECK(r.stderr_text.find("parse.expected-token") != std::string::npos);
    CHECK_FALSE(fs::exists(d.path / "out.wav"));
  }
  SECTION("semantic errors are reported too") {
    write(d.path / "bad.lvce", "note C4 1/4;\n");
    const auto r = run({utf8(d.path / "bad.lvce"), "--bank", bank, "--out", out, "--cache", cache});
    CHECK(r.exit_code == 1);
    CHECK(r.stderr_text.find("sema.misplaced-event") != std::string::npos);
  }
  SECTION("a lyric missing from the bank is a warning, not a failure") {
    write(d.path / "s.lvce", "track t { part p { note C4 1/4 \"か\"; note D4 1/4 \"ぬ\"; } }\n");
    const auto r = run({utf8(d.path / "s.lvce"), "--bank", bank, "--out", out, "--cache", cache});
    CHECK(r.exit_code == 0);
    CHECK(r.stderr_text.find("alias-not-found") != std::string::npos);
    CHECK(fs::exists(d.path / "out.wav"));
  }
  SECTION("usage errors") {
    write(d.path / "s.lvce", kSong);
    const std::string song = utf8(d.path / "s.lvce");
    CHECK(run({}).exit_code == 1);
    CHECK(run({song}).exit_code == 1);
    CHECK(run({song, "--bank", bank}).exit_code == 1);  // no --out
    CHECK(run({song, "--bank", bank, "--out", out, "--frobnicate"}).exit_code == 1);
    CHECK(run({song, "--bank", bank, "--out", out, "--format", "8"}).exit_code == 1);
    CHECK(run({song, "--bank", utf8(d.path / "no-bank"), "--out", out, "--cache", cache}).exit_code == 1);
    CHECK(run({utf8(d.path / "missing.lvce"), "--bank", bank, "--out", out}).exit_code == 1);
    CHECK(run({song, "--bank", bank, "--out", out, "--cache", cache, "--resampler", utf8(d.path / "no-such-exe")}).exit_code == 1);
    CHECK_FALSE(fs::exists(d.path / "out.wav"));
  }
}

#ifdef LVCE_FAKE_RESAMPLER_PATH
TEST_CASE("lvce_render drives an external resampler process", "[tool][render-tool]") {
  // Make the fake fail the way straycat-rs does on an empty pitch curve (a real-run regression).
#ifdef _WIN32
  _putenv_s("LVCE_FAKE_REQUIRE_PITCH", "1");
#else
  setenv("LVCE_FAKE_REQUIRE_PITCH", "1", 1);
#endif
  TempDir d;
  make_bank(d.path / "bank");
  write(d.path / "song.lvce", kSong);
  const auto r = run({utf8(d.path / "song.lvce"), "--bank", utf8(d.path / "bank"), "--out", utf8(d.path / "out.wav"), "--cache", utf8(d.path / "cache"),
                      "--resampler", LVCE_FAKE_RESAMPLER_PATH, "--jobs", "2"});
  REQUIRE(r.succeeded());
  CHECK(r.stdout_text.find("3 rendered") != std::string::npos);
  CHECK(read_wav_file(d.path / "out.wav")->duration_s() > 2.0);
}
#endif

TEST_CASE("lvce_render says why a song cannot be read, and rejects --loop without --play", "[tool][render-tool]") {
  TempDir d;
  make_bank(d.path / "bank");
  const auto missing = run({utf8(d.path / "nope.lvce"), "--bank", utf8(d.path / "bank"), "--play"});
  CHECK(missing.exit_code == 1);
  CHECK(missing.stderr_text.find("there is no file at") != std::string::npos);
  const auto folder = run({utf8(d.path / "bank"), "--bank", utf8(d.path / "bank"), "--play"});
  CHECK(folder.stderr_text.find("is a folder") != std::string::npos);
  const auto loop = run({"x.lvce", "--bank", "b", "--out", "o.wav", "--loop"});
  CHECK(loop.exit_code == 1);
  CHECK(loop.stderr_text.find("usage:") != std::string::npos);
}

#endif  // LVCE_RENDER_TOOL_PATH
