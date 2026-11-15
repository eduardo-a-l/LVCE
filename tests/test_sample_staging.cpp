#include <catch2/catch_test_macros.hpp>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <lvce/render/external_tools.hpp>
#include <lvce/render/resampler_probe.hpp>
#include <lvce/render/sample_staging.hpp>
#include <thread>

#include "helpers/wav_io.hpp"

using namespace lvce::render;
namespace fs = std::filesystem;
using namespace std::chrono_literals;

namespace {

struct TempDir {
  fs::path path;
  TempDir() {
    static int counter = 0;
    path = fs::temp_directory_path() / ("lvce_ss_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) +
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

std::string slurp(const fs::path& p) {
  std::ifstream f(p, std::ios::binary);
  return {std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>()};
}

std::size_t count_entries(const fs::path& dir) {
  std::size_t n = 0;
  for (const auto& e : fs::directory_iterator(dir)) {
    (void)e;
    ++n;
  }
  return n;
}

bool has(const std::string& s, const char* part) { return s.find(part) != std::string::npos; }

// "_<kana>.wav", the name that defeats moresampler.
const fs::path kKanaName = fs::path(u8"_\u3042.wav");

}  // namespace

TEST_CASE("staging: ASCII path detection", "[staging]") {
  CHECK(SampleStaging::is_ascii_path("C:/tmp/a b/c.wav"));
  CHECK_FALSE(SampleStaging::is_ascii_path(fs::path(u8"/tmp/\u3042.wav")));
  CHECK_FALSE(SampleStaging::is_ascii_path(fs::path(u8"/t\u00e9mp/a.wav")));
}

TEST_CASE("staging: copies the sample and its frq to an ASCII path", "[staging]") {
  TempDir d;
  write(d.path / "bank" / kKanaName, "WAVDATA");
  write(d.path / "bank" / fs::path(u8"_\u3042_wav.frq"), "FRQDATA");
  const SampleStaging st(d.path / "stage");
  const auto r = st.stage(d.path / "bank" / kKanaName);
  REQUIRE(r.has_value());
  CHECK_FALSE(r->reused);
  CHECK(SampleStaging::is_ascii_path(r->wav));
  CHECK(slurp(r->wav) == "WAVDATA");
  CHECK(slurp(r->wav.parent_path() / "input_wav.frq") == "FRQDATA");
  // The source bank is untouched.
  CHECK(count_entries(d.path / "bank") == 2);
}

TEST_CASE("staging: an unchanged sample is reused", "[staging]") {
  TempDir d;
  write(d.path / "bank" / "a.wav", "ONE");
  const SampleStaging st(d.path / "stage");
  const auto first = st.stage(d.path / "bank" / "a.wav");
  const auto second = st.stage(d.path / "bank" / "a.wav");
  REQUIRE(first.has_value());
  REQUIRE(second.has_value());
  CHECK_FALSE(first->reused);
  CHECK(second->reused);
  CHECK(first->wav == second->wav);
  CHECK(count_entries(d.path / "stage") == 1);  // no leftover temporary folders

  // Something a resampler wrote next to its input survives, because the folder is reused.
  write(first->wav.parent_path() / "input.wav.llsm", "ANALYSIS");
  CHECK(slurp(st.stage(d.path / "bank" / "a.wav")->wav.parent_path() / "input.wav.llsm") == "ANALYSIS");
}

TEST_CASE("staging: a changed sample is staged afresh", "[staging]") {
  TempDir d;
  write(d.path / "bank" / "a.wav", "ONE");
  const SampleStaging st(d.path / "stage");
  const auto before = st.stage(d.path / "bank" / "a.wav");
  write(d.path / "bank" / "a.wav", "TWO-LONGER");  // size changes
  const auto after = st.stage(d.path / "bank" / "a.wav");
  REQUIRE(before.has_value());
  REQUIRE(after.has_value());
  CHECK_FALSE(after->reused);
  CHECK(before->wav != after->wav);
  CHECK(slurp(after->wav) == "TWO-LONGER");
  CHECK(slurp(before->wav) == "ONE");  // the old staging is not rewritten in place

  // Same size, different modification time.
  write(d.path / "bank" / "a.wav", "SIX-LONGER");
  fs::last_write_time(d.path / "bank" / "a.wav", fs::last_write_time(d.path / "bank" / "a.wav") + 10s);
  CHECK(st.stage(d.path / "bank" / "a.wav")->wav != after->wav);
}

TEST_CASE("staging: different samples never share a folder", "[staging]") {
  TempDir d;
  write(d.path / "bank" / "a.wav", "SAME");
  write(d.path / "bank" / "b.wav", "SAME");  // identical content, different sample
  const SampleStaging st(d.path / "stage");
  const auto a = st.stage(d.path / "bank" / "a.wav");
  const auto b = st.stage(d.path / "bank" / "b.wav");
  REQUIRE(a.has_value());
  REQUIRE(b.has_value());
  CHECK(a->wav != b->wav);
}

TEST_CASE("staging: errors", "[staging]") {
  TempDir d;
  const SampleStaging st(d.path / "stage");
  CHECK_FALSE(st.stage(d.path / "missing.wav").has_value());
  write(d.path / "a.wav", "x");
  const SampleStaging bad_root(d.path / fs::path(u8"\u3042"));
  const auto r = bad_root.stage(d.path / "a.wav");
  REQUIRE_FALSE(r.has_value());
  CHECK(has(r.error(), "ASCII"));
}

TEST_CASE("staging: concurrent staging of one sample yields one consistent copy", "[staging]") {
  TempDir d;
  write(d.path / "bank" / "a.wav", std::string(200000, 'x'));
  const SampleStaging st(d.path / "stage");
  std::vector<std::thread> threads;
  std::atomic<int> ok{0};
  std::vector<fs::path> paths(8);
  for (int i = 0; i < 8; ++i) {
    threads.emplace_back([&, i] {
      const auto r = st.stage(d.path / "bank" / "a.wav");
      if (r && fs::file_size(r->wav) == 200000) {
        paths[static_cast<std::size_t>(i)] = r->wav;
        ++ok;
      }
    });
  }
  for (auto& t : threads) t.join();
  CHECK(ok == 8);
  for (const auto& p : paths) CHECK(p == paths[0]);
  CHECK(count_entries(d.path / "stage") == 1);
}

TEST_CASE("resampler adapter: a non-ASCII sample fails without staging and works with it", "[staging][external]") {
  TempDir d;
  const auto sample = d.path / "bank" / kKanaName;
  fs::create_directories(sample.parent_path());
  lvce::testing::write_wav(sample, {44100, {0, 1, 2, 3}});

  ResamplerRequest req;
  req.input_wav = sample;
  req.output_wav = d.path / "out.wav";
  req.midi_note = 69;
  req.flags = "asciionly";  // the fake behaves like moresampler: refuses non-ASCII paths
  req.length_ms = 300;

  ExternalToolConfig plain;
  plain.executable = LVCE_FAKE_RESAMPLER_PATH;
  const auto failed = ExternalResampler(plain).resample(req);
  REQUIRE_FALSE(failed.has_value());
  CHECK(failed.error().kind == RenderError::Kind::ToolFailed);
  // The exact code differs by platform: on Windows an ordinary program receives its arguments in
  // the ANSI code page, so the kana is already "?" and the fake reports "input not found" (2)
  // before its own ASCII check (5) can fire. Either way the tool fails without staging.
  CHECK(failed.error().exit_code != 0);

  ExternalToolConfig staged = plain;
  staged.staging = std::make_shared<SampleStaging>(d.path / "stage");
  const auto ok = ExternalResampler(staged).resample(req);
  REQUIRE(ok.has_value());
  CHECK(fs::exists(req.output_wav));
  // The tool saw the staged ASCII path, not the bank path.
  std::ifstream log(req.output_wav.string() + ".args.txt");
  std::string first;
  std::getline(log, first);
  CHECK(SampleStaging::is_ascii_path(first));
  CHECK(first.find("input.wav") != std::string::npos);

  // A second render reuses the staged sample.
  REQUIRE(ExternalResampler(staged).resample(req).has_value());
  CHECK(count_entries(d.path / "stage") == 1);
}

TEST_CASE("resampler adapter: an ASCII sample is passed through untouched", "[staging][external]") {
  TempDir d;
  const auto sample = d.path / "bank" / "plain.wav";
  fs::create_directories(sample.parent_path());
  lvce::testing::write_wav(sample, {44100, {0, 1, 2, 3}});
  ResamplerRequest req;
  req.input_wav = sample;
  req.output_wav = d.path / "out.wav";
  req.length_ms = 300;
  ExternalToolConfig cfg;
  cfg.executable = LVCE_FAKE_RESAMPLER_PATH;
  cfg.staging = std::make_shared<SampleStaging>(d.path / "stage");
  REQUIRE(ExternalResampler(cfg).resample(req).has_value());
  CHECK_FALSE(fs::exists(d.path / "stage"));  // nothing was staged
}

TEST_CASE("resampler adapter: staging failure is an InvalidRequest", "[staging][external]") {
  TempDir d;
  ResamplerRequest req;
  req.input_wav = d.path / kKanaName;  // does not exist
  req.output_wav = d.path / "out.wav";
  req.length_ms = 300;
  ExternalToolConfig cfg;
  cfg.executable = LVCE_FAKE_RESAMPLER_PATH;
  cfg.staging = std::make_shared<SampleStaging>(d.path / "stage");
  const auto r = ExternalResampler(cfg).resample(req);
  REQUIRE_FALSE(r.has_value());
  CHECK(r.error().kind == RenderError::Kind::InvalidRequest);
  CHECK(has(r.error().message, "cannot stage"));
}

TEST_CASE("diagnostics: errors reported on stdout are not lost", "[staging][external]") {
  TempDir d;
  const auto sample = d.path / "in.wav";
  lvce::testing::write_wav(sample, {44100, {0, 1, 2, 3}});
  ResamplerRequest req;
  req.input_wav = sample;
  req.output_wav = d.path / "out.wav";
  req.flags = "stdouterr";
  req.length_ms = 300;
  ExternalToolConfig cfg;
  cfg.executable = LVCE_FAKE_RESAMPLER_PATH;
  const auto r = ExternalResampler(cfg).resample(req);
  REQUIRE_FALSE(r.has_value());
  CHECK(r.error().exit_code == 4);
  CHECK(has(r.error().stderr_excerpt, "oops on stdout"));
}

TEST_CASE("probe: a tool that explains itself on stdout is quoted in the problem", "[staging][probe]") {
  TempDir d;
  write(d.path / "oto.ini", "x.wav=a,0,0,0,0,0\n");
  write(d.path / "x.wav", "RIFF");
  ResamplerProbeConfig c;
  c.resampler = LVCE_FAKE_RESAMPLER_PATH;
  c.bank = d.path;
  c.flags = "stdouterr";
  const auto r = run_resampler_probe(c);
  REQUIRE(r.has_value());
  REQUIRE_FALSE(r->ok());
  CHECK(has(r->problems[0], "exited with code 4"));
  CHECK(has(r->problems[0], "oops on stdout"));
  std::error_code ec;
  fs::remove_all(r->work_dir, ec);
}
