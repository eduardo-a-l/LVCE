#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include <lvce/lang/compile.hpp>
#include <lvce/render/cache.hpp>
#include <lvce/render/executor.hpp>
#include <lvce/render/render_project.hpp>
#include <lvce/render/tone_resampler.hpp>

using namespace lvce::render;
using Catch::Matchers::WithinAbs;
namespace core = lvce::core;
namespace vb = lvce::voicebank;
namespace ph = lvce::phonemizer;
namespace fs = std::filesystem;

namespace {

struct TempDir {
  fs::path path;
  TempDir() {
    static int counter = 0;
    path = fs::temp_directory_path() /
           ("lvce_exec_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + "_" + std::to_string(counter++));
    fs::create_directories(path);
  }
  ~TempDir() {
    std::error_code ec;
    fs::remove_all(path, ec);
  }
};

// Lines of "wav=alias" sharing wavs are allowed: pass the wav name per alias.
struct Entry {
  std::string alias;
  std::string wav;
  double pre = 80, overlap = 30, consonant = 50;
};

vb::Voicebank make_bank(TempDir& dir, const std::vector<Entry>& entries) {
  std::string oto;
  std::set<std::string> made;
  for (const auto& e : entries) {
    oto += e.wav + "=" + e.alias + ",10," + std::to_string(e.consonant) + ",-20," + std::to_string(e.pre) + "," + std::to_string(e.overlap) + "\n";
    if (made.insert(e.wav).second) std::ofstream(dir.path / e.wav, std::ios::binary) << "RIFFfake";
  }
  std::ofstream(dir.path / "oto.ini", std::ios::binary) << oto;
  auto bank = vb::load_voicebank(dir.path);
  REQUIRE(bank.has_value());
  return std::move(*bank);
}

std::vector<Entry> simple_entries(const std::vector<std::string>& aliases) {
  std::vector<Entry> v;
  int i = 0;
  for (const auto& a : aliases) v.push_back({a, "s" + std::to_string(i++) + ".wav"});
  return v;
}

ph::PhonemeEvent ev(const vb::Voicebank& bank, const std::string& alias, std::int64_t start, std::int64_t dur, int midi = 60) {
  static std::uint64_t counter = 1000;
  ph::PhonemeEvent e;
  e.note = core::EventIdentity::from_source(core::SyntaxNodeId{counter++});
  e.midi_note = midi;
  e.start = core::Ticks{start};
  e.duration = core::Ticks{dur};
  e.symbol = alias;
  e.alias = alias;
  const auto& refs = bank.lookup(alias);
  if (!refs.empty()) e.entry = refs.front();
  return e;
}

core::TempoMap tempo120() { return *core::TempoMap::create({{core::Ticks{0}, 120.0}}); }

PlanOptions opts() {
  PlanOptions o;
  o.resampler_id = "test 1";
  o.sample_fingerprint = [](const fs::path&) { return std::string("fp"); };
  return o;
}

RenderPlan make_plan(const vb::Voicebank& bank, const std::vector<ph::PhonemeEvent>& events) {
  return plan_render(tempo120(), events, bank, opts());
}

// Tone backend with fault injection and instrumentation.
class TestResampler final : public Resampler {
 public:
  ToneResampler tone;
  std::atomic<int> calls{0};
  std::function<std::optional<RenderError>(const ResamplerRequest&)> inject;
  std::function<void(int)> after_call;  // called with the call number
  std::chrono::milliseconds delay{0};
  bool throw_on_call = false;
  bool write_nothing = false;
  bool write_empty = false;

  std::mutex m;
  std::map<std::string, int> active;
  int max_same_path = 0;
  int active_total = 0;
  int max_total = 0;

  BackendCapabilities capabilities() const override { return tone.capabilities(); }
  std::expected<void, RenderError> resample(const ResamplerRequest& r, std::stop_token stop) override {
    const int n = ++calls;
    {
      std::lock_guard lock(m);
      max_same_path = std::max(max_same_path, ++active[r.input_wav.string()]);
      max_total = std::max(max_total, ++active_total);
    }
    if (delay.count() > 0) std::this_thread::sleep_for(delay);
    std::expected<void, RenderError> result;
    if (throw_on_call) {
      leave(r);
      throw std::runtime_error("boom");
    }
    if (inject) {
      if (auto e = inject(r)) {
        leave(r);
        return std::unexpected(*e);
      }
    }
    if (write_nothing) {
      result = {};
    } else if (write_empty) {
      AudioBuffer empty;
      result = write_wav_file(r.output_wav, empty, WavSampleFormat::Pcm16).has_value() ? std::expected<void, RenderError>{} : std::expected<void, RenderError>{std::unexpected(RenderError{})};
    } else {
      result = tone.resample(r, stop);
    }
    leave(r);
    if (after_call) after_call(n);
    return result;
  }

 private:
  void leave(const ResamplerRequest& r) {
    std::lock_guard lock(m);
    --active[r.input_wav.string()];
    --active_total;
  }
};

RenderError tool_failure(const std::string& what) {
  RenderError e;
  e.kind = RenderError::Kind::ToolFailed;
  e.message = what;
  e.exit_code = 3;
  e.stderr_excerpt = "audioread failed";
  return e;
}

RenderKey fake_key(const std::string& text, std::uint64_t hash) {
  RenderKey k;
  k.canonical = text;
  k.hash = hash;
  return k;
}

AudioBuffer wave(float base, std::size_t frames = 1000) {
  AudioBuffer a;
  for (std::size_t i = 0; i < frames; ++i) a.samples.push_back(base + static_cast<float>(i) * 1e-4F);
  return a;
}

}  // namespace

TEST_CASE("cache: memory and disk round trip", "[render][cache]") {
  TempDir d;
  CacheConfig cfg;
  cfg.directory = d.path / "cache";
  const auto key = fake_key("key one", 0x1111);
  const auto audio = wave(0.25F);
  {
    RenderCache c(cfg);
    CHECK(fs::is_directory(c.work_dir()));
    CHECK(c.lookup(key) == nullptr);
    const auto stored = c.store(key, audio);
    REQUIRE(stored != nullptr);
    CHECK(stored->samples == audio.samples);
    const auto hit = c.lookup(key);
    REQUIRE(hit != nullptr);
    CHECK(hit->samples == audio.samples);
    CHECK(hit == stored);  // the same shared buffer
    const auto s = c.stats();
    CHECK(s.misses == 1);
    CHECK(s.memory_hits == 1);
    CHECK(s.stores == 1);
    CHECK(s.disk_errors == 0);
    CHECK(c.disk_bytes() > 0);
  }
  RenderCache fresh(cfg);  // a new process: nothing in memory, but the disk entry is found
  const auto hit = fresh.lookup(key);
  REQUIRE(hit != nullptr);
  CHECK(hit->samples == audio.samples);  // bit-identical
  CHECK(hit->sample_rate == audio.sample_rate);
  CHECK(fresh.stats().disk_hits == 1);
  CHECK(fresh.lookup(key) != nullptr);
  CHECK(fresh.stats().memory_hits == 1);  // and now it is in memory
}

TEST_CASE("cache: a hash collision can never return the wrong audio", "[render][cache]") {
  TempDir d;
  CacheConfig cfg;
  cfg.directory = d.path;
  const auto a = fake_key("canonical A", 0xABCD);
  const auto b = fake_key("canonical B", 0xABCD);  // same file name stem, different content
  REQUIRE(a.filename_stem() == b.filename_stem());
  {
    RenderCache c(cfg);
    c.store(a, wave(0.1F));
    CHECK(c.lookup(b) == nullptr);  // memory index is keyed by the full text
  }
  RenderCache fresh(cfg);
  CHECK(fresh.lookup(b) == nullptr);  // and so is the disk check
  CHECK(fresh.lookup(a) != nullptr);  // the genuine entry is untouched
}

TEST_CASE("cache: damaged entries are misses, not errors", "[render][cache]") {
  TempDir d;
  CacheConfig cfg;
  cfg.directory = d.path;
  const auto key = fake_key("damage me", 0x42);
  {
    RenderCache c(cfg);
    c.store(key, wave(0.3F));
  }
  const auto wav = d.path / (key.filename_stem() + ".wav");
  const auto keyfile = d.path / (key.filename_stem() + ".key");
  const auto good_wav = [&] {
    std::ifstream in(wav, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  }();
  SECTION("garbage audio") {
    std::ofstream(wav, std::ios::binary | std::ios::trunc) << "this is not a wav file";
    RenderCache c(cfg);
    CHECK(c.lookup(key) == nullptr);
  }
  SECTION("audio cut short") {
    std::ofstream(wav, std::ios::binary | std::ios::trunc) << good_wav.substr(0, good_wav.size() / 2);
    RenderCache c(cfg);
    CHECK(c.lookup(key) == nullptr);
  }
  SECTION("missing key file") {
    fs::remove(keyfile);
    RenderCache c(cfg);
    CHECK(c.lookup(key) == nullptr);
  }
  SECTION("missing audio file") {
    fs::remove(wav);
    RenderCache c(cfg);
    CHECK(c.lookup(key) == nullptr);
  }
  SECTION("a key file with other content") {
    std::ofstream(keyfile, std::ios::binary | std::ios::trunc) << "something else";
    RenderCache c(cfg);
    CHECK(c.lookup(key) == nullptr);
  }
  SECTION("after a damaged read the entry can be stored again") {
    std::ofstream(wav, std::ios::binary | std::ios::trunc) << "junk";
    RenderCache c(cfg);
    CHECK(c.lookup(key) == nullptr);
    c.store(key, wave(0.3F));
    RenderCache again(cfg);
    CHECK(again.lookup(key) != nullptr);
  }
}

TEST_CASE("cache: disk limit evicts the oldest entries", "[render][cache]") {
  TempDir d;
  CacheConfig cfg;
  cfg.directory = d.path;
  // Each entry is 1000 floats = 4000 bytes of audio plus a header; allow about two.
  cfg.max_disk_bytes = 9000;
  RenderCache c(cfg);
  std::vector<RenderKey> keys;
  const auto base = fs::file_time_type::clock::now() - std::chrono::hours(10);
  for (int i = 0; i < 4; ++i) {
    keys.push_back(fake_key("entry " + std::to_string(i), 0x100 + static_cast<std::uint64_t>(i)));
    c.store(keys.back(), wave(0.1F * static_cast<float>(i)));
    // Give each entry a distinct, increasing age (file time resolution can be coarse).
    std::error_code ec;
    fs::last_write_time(d.path / (keys.back().filename_stem() + ".wav"), base + std::chrono::minutes(i), ec);
  }
  CHECK(c.disk_bytes() <= cfg.max_disk_bytes);
  CHECK(c.stats().disk_evictions >= 2);
  RenderCache fresh(cfg);  // look at the disk only
  CHECK(fresh.lookup(keys[0]) == nullptr);
  CHECK(fresh.lookup(keys[1]) == nullptr);
  CHECK(fresh.lookup(keys[3]) != nullptr);  // the newest survives
  // an evicted entry leaves no orphan key file behind
  CHECK_FALSE(fs::exists(d.path / (keys[0].filename_stem() + ".key")));
}

TEST_CASE("cache: a hit refreshes the entry's age", "[render][cache]") {
  TempDir d;
  CacheConfig cfg;
  cfg.directory = d.path;
  cfg.max_disk_bytes = 9000;
  const auto old_key = fake_key("old but used", 0x201);
  const auto other = fake_key("other", 0x202);
  const auto base = fs::file_time_type::clock::now() - std::chrono::hours(10);
  {
    RenderCache c(cfg);
    c.store(old_key, wave(0.1F));
    c.store(other, wave(0.2F));
    std::error_code ec;
    fs::last_write_time(d.path / (old_key.filename_stem() + ".wav"), base, ec);
    fs::last_write_time(d.path / (other.filename_stem() + ".wav"), base + std::chrono::minutes(1), ec);
  }
  RenderCache c(cfg);
  REQUIRE(c.lookup(old_key) != nullptr);  // disk hit: now the most recently used
  c.store(fake_key("newcomer", 0x203), wave(0.3F));  // forces an eviction
  RenderCache fresh(cfg);
  CHECK(fresh.lookup(old_key) != nullptr);
  CHECK(fresh.lookup(other) == nullptr);  // the untouched one went instead
}

TEST_CASE("cache: memory-only mode and the memory limit", "[render][cache]") {
  TempDir d;
  SECTION("max_disk_bytes = 0 writes nothing to disk") {
    CacheConfig cfg;
    cfg.directory = d.path;
    cfg.max_disk_bytes = 0;
    RenderCache c(cfg);
    const auto key = fake_key("mem", 1);
    c.store(key, wave(0.5F));
    CHECK(c.lookup(key) != nullptr);
    CHECK(c.disk_bytes() == 0);
    RenderCache fresh(cfg);
    CHECK(fresh.lookup(key) == nullptr);
  }
  SECTION("the memory LRU drops old entries; the disk still has them") {
    CacheConfig cfg;
    cfg.directory = d.path;
    cfg.max_memory_bytes = 9000;  // two 4000-byte buffers
    RenderCache c(cfg);
    const auto k1 = fake_key("m1", 1), k2 = fake_key("m2", 2), k3 = fake_key("m3", 3);
    c.store(k1, wave(0.1F));
    c.store(k2, wave(0.2F));
    c.store(k3, wave(0.3F));
    CHECK(c.lookup(k3) != nullptr);
    CHECK(c.lookup(k2) != nullptr);
    CHECK(c.stats().memory_hits == 2);
    const auto before = c.stats().disk_hits;
    const auto first = c.lookup(k1);  // evicted from memory, found on disk
    REQUIRE(first != nullptr);
    CHECK(c.stats().disk_hits == before + 1);
    CHECK(first->samples == wave(0.1F).samples);
  }
  SECTION("an entry bigger than the memory limit is still returned and still on disk") {
    CacheConfig cfg;
    cfg.directory = d.path;
    cfg.max_memory_bytes = 100;
    RenderCache c(cfg);
    const auto key = fake_key("big", 9);
    const auto stored = c.store(key, wave(0.5F));
    REQUIRE(stored != nullptr);
    const auto hit = c.lookup(key);
    REQUIRE(hit != nullptr);
    CHECK(c.stats().disk_hits == 1);
  }
}

TEST_CASE("cache: clear removes everything", "[render][cache]") {
  TempDir d;
  CacheConfig cfg;
  cfg.directory = d.path;
  RenderCache c(cfg);
  const auto key = fake_key("gone", 7);
  c.store(key, wave(0.5F));
  std::ofstream(c.work_dir() / "leftover.wav") << "x";
  c.clear();
  CHECK(c.lookup(key) == nullptr);
  CHECK(c.disk_bytes() == 0);
  CHECK_FALSE(fs::exists(c.work_dir() / "leftover.wav"));
  CHECK(fs::is_directory(c.work_dir()));
  c.store(key, wave(0.5F));  // and it works afterwards
  CHECK(c.lookup(key) != nullptr);
}

TEST_CASE("cache: concurrent use", "[render][cache]") {
  TempDir d;
  CacheConfig cfg;
  cfg.directory = d.path;
  cfg.max_memory_bytes = 20000;  // forces memory evictions during the run
  RenderCache c(cfg);
  std::atomic<int> wrong{0};
  std::vector<std::thread> threads;
  for (int t = 0; t < 8; ++t) {
    threads.emplace_back([&, t] {
      for (int i = 0; i < 60; ++i) {
        const int id = (t * 7 + i) % 25;
        const auto key = fake_key("k" + std::to_string(id), 0x900 + static_cast<std::uint64_t>(id));
        if (const auto hit = c.lookup(key)) {
          if (hit->samples.empty() || hit->samples[0] != static_cast<float>(id)) ++wrong;
        } else {
          AudioBuffer a;
          a.samples.assign(500, static_cast<float>(id));
          c.store(key, std::move(a));
        }
      }
    });
  }
  for (auto& th : threads) th.join();
  CHECK(wrong == 0);
  RenderCache fresh(cfg);
  for (int id = 0; id < 25; ++id) {
    const auto hit = fresh.lookup(fake_key("k" + std::to_string(id), 0x900 + static_cast<std::uint64_t>(id)));
    if (hit) CHECK(hit->samples[0] == static_cast<float>(id));
  }
}

TEST_CASE("executor: renders a plan and fills the cache", "[render][exec]") {
  TempDir d, c;
  const auto bank = make_bank(d, simple_entries({"あ", "か", "さ"}));
  std::vector<ph::PhonemeEvent> events;
  for (int i = 0; i < 6; ++i) events.push_back(ev(bank, i % 2 ? "か" : "あ", i * 960, 480, 60 + i));
  const auto plan = make_plan(bank, events);
  REQUIRE(plan.segments.size() == 6);
  RenderCache cache(CacheConfig{c.path});
  TestResampler rs;
  const auto r = execute_plan(plan, rs, cache);
  CHECK(r.rendered == 6);
  CHECK(r.cached == 0);
  CHECK(r.failed == 0);
  CHECK(r.renders_launched == 6);
  REQUIRE(r.segments.size() == 6);
  for (std::size_t i = 0; i < 6; ++i) {
    REQUIRE(r.segments[i].audio != nullptr);
    CHECK(r.segments[i].status == SegmentStatus::Rendered);
    // the resampler returned at least what was requested
    CHECK(r.segments[i].audio->duration_s() * 1000.0 >= plan.segments[i].request.length_ms - 1e-6);
  }
  // nothing is left behind in the work directory
  CHECK(fs::is_empty(cache.work_dir()));

  SECTION("a second run is served entirely from the cache") {
    TestResampler rs2;
    const auto again = execute_plan(plan, rs2, cache);
    CHECK(again.cached == 6);
    CHECK(again.rendered == 0);
    CHECK(rs2.calls == 0);
    for (std::size_t i = 0; i < 6; ++i) CHECK(again.segments[i].audio->samples == r.segments[i].audio->samples);
  }
  SECTION("so is a new cache object on the same directory, bit for bit") {
    RenderCache reopened(CacheConfig{c.path});
    TestResampler rs2;
    const auto again = execute_plan(plan, rs2, reopened);
    CHECK(again.cached == 6);
    CHECK(rs2.calls == 0);
    for (std::size_t i = 0; i < 6; ++i) CHECK(again.segments[i].audio->samples == r.segments[i].audio->samples);
  }
  SECTION("an edit re-renders only what changed") {
    auto edited = events;
    edited[2].midi_note = 80;  // one note changes pitch
    const auto plan2 = make_plan(bank, edited);
    TestResampler rs2;
    const auto again = execute_plan(plan2, rs2, cache);
    CHECK(again.cached == 5);
    CHECK(again.rendered == 1);
    CHECK(rs2.calls == 1);
  }
  SECTION("moving a note in time does not invalidate it") {
    auto moved = events;
    for (auto& e : moved) e.start = core::Ticks{e.start.value + 4800};
    TestResampler rs2;
    const auto again = execute_plan(make_plan(bank, moved), rs2, cache);
    CHECK(again.cached == 6);
    CHECK(rs2.calls == 0);
  }
}

TEST_CASE("executor: identical jobs are rendered once", "[render][exec]") {
  TempDir d, c;
  const auto bank = make_bank(d, simple_entries({"あ"}));
  std::vector<ph::PhonemeEvent> events;
  for (int i = 0; i < 5; ++i) events.push_back(ev(bank, "あ", i * 960, 480, 60));  // same sample, pitch, length
  const auto plan = make_plan(bank, events);
  RenderCache cache(CacheConfig{c.path});
  TestResampler rs;
  const auto r = execute_plan(plan, rs, cache);
  CHECK(rs.calls == 1);
  CHECK(r.renders_launched == 1);
  CHECK(r.rendered == 5);  // counts are of segments
  for (std::size_t i = 1; i < 5; ++i) CHECK(r.segments[i].audio == r.segments[0].audio);  // one shared buffer
}

TEST_CASE("executor: a failure affects only its own segment", "[render][exec]") {
  TempDir d, c;
  const auto bank = make_bank(d, simple_entries({"あ"}));
  std::vector<ph::PhonemeEvent> events;
  for (int i = 0; i < 4; ++i) events.push_back(ev(bank, "あ", i * 960, 480, 60 + i));
  const auto plan = make_plan(bank, events);
  RenderCache cache(CacheConfig{c.path});
  TestResampler rs;
  rs.inject = [](const ResamplerRequest& r) -> std::optional<RenderError> {
    if (r.midi_note == 62) return tool_failure("cannot open sample");
    return std::nullopt;
  };
  const auto r = execute_plan(plan, rs, cache);
  CHECK(r.rendered == 3);
  CHECK(r.failed == 1);
  CHECK(r.segments[2].status == SegmentStatus::Failed);
  CHECK(r.segments[2].audio == nullptr);
  CHECK(r.segments[2].message.find("tool failed") != std::string::npos);
  CHECK(r.segments[2].message.find("cannot open sample") != std::string::npos);
  CHECK(r.segments[2].message.find("exit code 3") != std::string::npos);
  CHECK(r.segments[2].message.find("audioread failed") != std::string::npos);  // the tool's own words
  CHECK(r.segments[0].status == SegmentStatus::Rendered);
  CHECK(r.segments[3].status == SegmentStatus::Rendered);
  // failures are not cached: a healthy resampler fixes it on the next run
  TestResampler healthy;
  const auto again = execute_plan(plan, healthy, cache);
  CHECK(again.cached == 3);
  CHECK(again.rendered == 1);
  CHECK(again.failed == 0);
}

TEST_CASE("executor: misbehaving resamplers are contained", "[render][exec]") {
  TempDir d, c;
  const auto bank = make_bank(d, simple_entries({"あ"}));
  const auto plan = make_plan(bank, {ev(bank, "あ", 0, 480)});
  RenderCache cache(CacheConfig{c.path});
  SECTION("an exception") {
    TestResampler rs;
    rs.throw_on_call = true;
    const auto r = execute_plan(plan, rs, cache);
    CHECK(r.failed == 1);
    CHECK(r.segments[0].message.find("exception") != std::string::npos);
  }
  SECTION("success without producing a file") {
    TestResampler rs;
    rs.write_nothing = true;
    const auto r = execute_plan(plan, rs, cache);
    CHECK(r.failed == 1);
    CHECK(r.segments[0].message.find("unreadable") != std::string::npos);
  }
  SECTION("success with an empty audio file") {
    TestResampler rs;
    rs.write_empty = true;
    const auto r = execute_plan(plan, rs, cache);
    CHECK(r.failed == 1);
    CHECK(r.segments[0].message.find("no audio") != std::string::npos);
  }
  CHECK(fs::is_empty(cache.work_dir()));
}

TEST_CASE("executor: cancellation", "[render][exec]") {
  TempDir d, c;
  const auto bank = make_bank(d, simple_entries({"あ"}));
  std::vector<ph::PhonemeEvent> events;
  for (int i = 0; i < 6; ++i) events.push_back(ev(bank, "あ", i * 960, 480, 50 + i));
  const auto plan = make_plan(bank, events);
  SECTION("before starting") {
    RenderCache cache(CacheConfig{c.path});
    TestResampler rs;
    std::stop_source src;
    src.request_stop();
    const auto r = execute_plan(plan, rs, cache, {}, src.get_token());
    CHECK(r.cancelled == 6);
    CHECK(rs.calls == 0);
    for (const auto& s : r.segments) CHECK(s.status == SegmentStatus::Cancelled);
  }
  SECTION("part way through") {
    RenderCache cache(CacheConfig{c.path});
    TestResampler rs;
    std::stop_source src;
    rs.after_call = [&](int n) {
      if (n == 2) src.request_stop();
    };
    ExecutorOptions o;
    o.jobs = 1;  // deterministic order
    const auto r = execute_plan(plan, rs, cache, o, src.get_token());
    CHECK(r.rendered == 2);
    CHECK(r.cancelled == 4);
    CHECK(rs.calls == 2);
    CHECK(r.rendered + r.cached + r.failed + r.cancelled == plan.segments.size());
    CHECK(r.segments[0].audio != nullptr);
    CHECK(r.segments[5].audio == nullptr);
  }
}

TEST_CASE("executor: parallel and serial runs agree", "[render][exec]") {
  TempDir d;
  const auto bank = make_bank(d, simple_entries({"あ", "か", "さ", "た"}));
  std::vector<ph::PhonemeEvent> events;
  const char* aliases[] = {"あ", "か", "さ", "た"};
  for (int i = 0; i < 24; ++i) events.push_back(ev(bank, aliases[i % 4], i * 960, 480, 48 + i));
  const auto plan = make_plan(bank, events);
  TempDir c1, c2;
  RenderCache cache1(CacheConfig{c1.path}), cache2(CacheConfig{c2.path});
  TestResampler serial, parallel;
  parallel.delay = std::chrono::milliseconds(3);
  ExecutorOptions o1;
  o1.jobs = 1;
  ExecutorOptions o4;
  o4.jobs = 4;
  std::vector<std::size_t> seen;
  o4.on_progress = [&](const ExecProgress& p) {
    seen.push_back(p.done);  // calls are serialized by the executor
    CHECK(p.total == 24);
  };
  const auto a = execute_plan(plan, serial, cache1, o1);
  const auto b = execute_plan(plan, parallel, cache2, o4);
  REQUIRE(a.rendered == 24);
  REQUIRE(b.rendered == 24);
  for (std::size_t i = 0; i < 24; ++i) CHECK(a.segments[i].audio->samples == b.segments[i].audio->samples);
  CHECK(parallel.max_total > 1);  // it really did run concurrently
  REQUIRE(seen.size() == 24);
  for (std::size_t i = 0; i < seen.size(); ++i) CHECK(seen[i] == i + 1);
}

TEST_CASE("executor: jobs on one sample file never overlap", "[render][exec]") {
  TempDir d, c;
  // Three aliases cut from the SAME wav (as in real banks), plus three other wavs.
  std::vector<Entry> entries = {{"a1", "shared.wav"}, {"a2", "shared.wav"}, {"a3", "shared.wav"}, {"b1", "o1.wav"}, {"b2", "o2.wav"}, {"b3", "o3.wav"}};
  const auto bank = make_bank(d, entries);
  std::vector<ph::PhonemeEvent> events;
  int slot = 0;
  for (const char* a : {"a1", "a2", "a3", "b1", "b2", "b3"}) {
    events.push_back(ev(bank, a, slot * 960, 480, 60 + slot));
    ++slot;
  }
  for (const char* a : {"a1", "a2", "a3"}) {
    events.push_back(ev(bank, a, slot * 960, 480, 70 + slot));
    ++slot;
  }
  const auto plan = make_plan(bank, events);
  RenderCache cache(CacheConfig{c.path});
  TestResampler rs;
  rs.delay = std::chrono::milliseconds(15);
  ExecutorOptions o;
  o.jobs = 4;
  const auto r = execute_plan(plan, rs, cache, o);
  CHECK(r.rendered == 9);
  CHECK(rs.max_same_path == 1);  // moresampler writes analysis next to its input: never concurrently
  CHECK(rs.max_total > 1);       // but different samples do run in parallel
}

TEST_CASE("executor: an empty plan", "[render][exec]") {
  TempDir c;
  RenderCache cache(CacheConfig{c.path});
  TestResampler rs;
  const auto r = execute_plan(RenderPlan{}, rs, cache);
  CHECK(r.segments.empty());
  CHECK(r.rendered + r.cached + r.failed + r.cancelled == 0);
}

namespace {

// Pitch of a window of the mixed output, by counting rising zero crossings.
double hz_in(const AudioBuffer& a, double pre_roll_s, double from_s, double to_s) {
  const auto i0 = static_cast<std::size_t>((from_s + pre_roll_s) * a.sample_rate);
  const auto i1 = static_cast<std::size_t>((to_s + pre_roll_s) * a.sample_rate);
  int crossings = 0;
  for (std::size_t i = i0 + 1; i < i1 && i < a.samples.size(); ++i) {
    if (a.samples[i - 1] < 0.0F && a.samples[i] >= 0.0F) ++crossings;
  }
  return static_cast<double>(crossings) / (to_s - from_s);
}

double peak_in(const AudioBuffer& a, double pre_roll_s, double from_s, double to_s) {
  const auto i0 = static_cast<std::size_t>((from_s + pre_roll_s) * a.sample_rate);
  const auto i1 = static_cast<std::size_t>((to_s + pre_roll_s) * a.sample_rate);
  double peak = 0;
  for (std::size_t i = i0; i < i1 && i < a.samples.size(); ++i) peak = std::max(peak, static_cast<double>(std::fabs(a.samples[i])));
  return peak;
}

}  // namespace

TEST_CASE("render_project: a song comes out with the right notes at the right times", "[render][exec][song]") {
  TempDir d, c;
  const auto bank = make_bank(d, simple_entries({"か", "さ"}));
  const auto song = lvce::lang::compile(R"(
tempo 120;
track t {
  part p {
    note C4 1/4 "か";
    note E4 1/4 "さ";
    rest 1/4;
    note G4 1/4 "か";
  }
}
)");
  REQUIRE_FALSE(song.has_errors());
  RenderCache cache(CacheConfig{c.path});
  TestResampler rs;
  SongRenderOptions o;
  o.plan.resampler_id = "tone";
  const auto r = render_project(song.project, bank, rs, cache, o);
  REQUIRE(r.complete());
  CHECK(r.segments == 3);
  CHECK(r.rendered + r.cached == 3);
  CHECK(r.diagnostics.empty());
  CHECK_THAT(r.pre_roll_s, WithinAbs(0.080, 1e-9));  // the first sample starts one preutterance before the beat
  CHECK(r.audio.sample_rate == 44100);
  CHECK(r.audio.channels == 1);

  // Pitch of each note, measured on the mixed audio (note onsets at 0, 0.5, [rest], 1.5 s).
  CHECK_THAT(hz_in(r.audio, r.pre_roll_s, 0.10, 0.40), WithinAbs(261.63, 4.0));  // C4
  CHECK_THAT(hz_in(r.audio, r.pre_roll_s, 0.60, 0.90), WithinAbs(329.63, 4.0));  // E4
  CHECK_THAT(hz_in(r.audio, r.pre_roll_s, 1.60, 1.95), WithinAbs(392.00, 4.0));  // G4
  // The rest is silent, and the audio is there where the notes are.
  CHECK(peak_in(r.audio, r.pre_roll_s, 1.08, 1.38) < 1e-4);
  CHECK(peak_in(r.audio, r.pre_roll_s, 0.2, 0.4) > 0.4);
  CHECK(peak_in(r.audio, r.pre_roll_s, 1.6, 1.9) > 0.4);
  // The crossfade between the legato notes does not dip: the level stays near the tone's amplitude.
  CHECK(peak_in(r.audio, r.pre_roll_s, 0.40, 0.48) > 0.4);
  // The last note ends with the song (about 2.0 s plus the pre-roll).
  CHECK_THAT(r.audio.duration_s(), WithinAbs(2.0 + 0.080, 0.05));
  CHECK(r.peak <= 1.0);

  SECTION("rendering again hits the cache and is bit-identical") {
    TestResampler rs2;
    const auto again = render_project(song.project, bank, rs2, cache, o);
    CHECK(rs2.calls == 0);
    CHECK(again.cached == 3);
    CHECK(again.audio.samples == r.audio.samples);
  }
  SECTION("stereo output duplicates the mono signal") {
    auto st = o;
    st.mix.channels = 2;
    TestResampler rs2;
    const auto s = render_project(song.project, bank, rs2, cache, st);
    CHECK(s.audio.channels == 2);
    CHECK(s.audio.frames() == r.audio.frames());
    CHECK(s.audio.samples[2 * 22050] == s.audio.samples[2 * 22050 + 1]);
  }
}

TEST_CASE("render_project: tracks are mixed together and can be selected", "[render][exec][song]") {
  TempDir d, c;
  const auto bank = make_bank(d, simple_entries({"か"}));
  const auto song = lvce::lang::compile(R"(
tempo 120;
track a { part p { note C4 1/2 "か"; } }
track b { part p { note G4 1/2 "か"; } }
)");
  REQUIRE_FALSE(song.has_errors());
  RenderCache cache(CacheConfig{c.path});
  TestResampler rs;
  SongRenderOptions o;
  o.plan.resampler_id = "tone";
  const auto both = render_project(song.project, bank, rs, cache, o);
  REQUIRE(both.complete());
  CHECK(both.segments == 2);
  CHECK(both.peak > 0.6);  // two 0.5-amplitude tones add up
  o.only_tracks = {"b"};
  const auto only_b = render_project(song.project, bank, rs, cache, o);
  CHECK(only_b.segments == 1);
  CHECK_THAT(hz_in(only_b.audio, only_b.pre_roll_s, 0.15, 0.45), WithinAbs(392.0, 5.0));
  o.only_tracks = {"nonexistent"};
  CHECK(render_project(song.project, bank, rs, cache, o).audio.frames() == 0);
}

TEST_CASE("render_project: problems are reported with their stage", "[render][exec][song]") {
  TempDir d, c;
  const auto bank = make_bank(d, simple_entries({"か"}));
  RenderCache cache(CacheConfig{c.path});
  SongRenderOptions o;
  o.plan.resampler_id = "tone";
  auto stages = [](const SongRenderResult& r) {
    std::vector<std::string> v;
    for (const auto& diag : r.diagnostics) v.push_back(diag.stage + ":" + diag.code);
    return v;
  };
  SECTION("an unknown phonemizer") {
    TestResampler rs;
    o.phonemizer_id = "nope";
    const auto r = render_project(lvce::lang::compile("track t { part p { note C4 1/4 \"か\"; } }").project, bank, rs, cache, o);
    CHECK(stages(r) == std::vector<std::string>{"phonemizer:render.unknown-phonemizer"});
    CHECK(r.diagnostics[0].severity == SongDiagnostic::Severity::Error);
    CHECK(r.audio.frames() == 0);
  }
  SECTION("a lyric the bank does not have is a phonemizer warning, and the rest still renders") {
    TestResampler rs;
    const auto song = lvce::lang::compile("tempo 120; track t { part p { note C4 1/4 \"か\"; note D4 1/4 \"ぬ\"; note E4 1/4 \"か\"; } }");
    const auto r = render_project(song.project, bank, rs, cache, o);
    CHECK(stages(r) == std::vector<std::string>{"phonemizer:phonemizer.alias-not-found"});
    CHECK(r.segments == 2);
    CHECK(r.complete());  // an unresolved phoneme is silence, not a render failure
    CHECK(r.diagnostics[0].track == "t");
  }
  SECTION("a failing segment is an error; the other segments still make it into the audio") {
    TestResampler rs;
    rs.inject = [](const ResamplerRequest& r) -> std::optional<RenderError> {
      if (r.midi_note == 62) return tool_failure("boom");
      return std::nullopt;
    };
    const auto song = lvce::lang::compile("tempo 120; track t { part p { note C4 1/4 \"か\"; note D4 1/4 \"か\"; note E4 1/4 \"か\"; } }");
    const auto r = render_project(song.project, bank, rs, cache, o);
    CHECK_FALSE(r.complete());
    CHECK(r.failed == 1);
    CHECK(r.rendered == 2);
    CHECK(stages(r) == std::vector<std::string>{"render:render.segment-failed"});
    CHECK(r.diagnostics[0].message.find("boom") != std::string::npos);
    CHECK(r.audio.frames() > 0);
  }
  SECTION("loud tracks clip, and the mixer says so") {
    TestResampler rs;
    const auto song = lvce::lang::compile(
        "tempo 120; track a { part p { note C4 1/2 \"か\"; } } track b { part p { note C4 1/2 \"か\"; } } track c { part p { note C4 1/2 \"か\"; } }");
    const auto r = render_project(song.project, bank, rs, cache, o);
    CHECK(r.peak > 1.4);
    CHECK(stages(r) == std::vector<std::string>{"mix:mix.clipping"});
    o.mix.gain_db = -6.0;
    TestResampler rs2;
    CHECK(render_project(song.project, bank, rs2, cache, o).diagnostics.empty());
  }
  SECTION("cancelled before it starts") {
    TestResampler rs;
    std::stop_source src;
    src.request_stop();
    const auto r = render_project(lvce::lang::compile("track t { part p { note C4 1/4 \"か\"; } }").project, bank, rs, cache, o, src.get_token());
    CHECK(rs.calls == 0);
    CHECK(stages(r) == std::vector<std::string>{"render:render.cancelled"});
    CHECK(r.diagnostics[0].severity == SongDiagnostic::Severity::Note);
  }
}

// Opt-in: the real Kasane Teto bank, rendered with the built-in tone backend. This checks that the
// real aliases, oto values and sample paths survive the whole pipeline and that the timing comes out
// as planned. It makes no claim about how real resampling sounds.
TEST_CASE("render_project: a song with the real bank (tone backend)", "[render][exec][song][real-bank]") {
  const char* env = std::getenv("LVCE_TEST_VOICEBANK_TETO");
  if (!env) SKIP("LVCE_TEST_VOICEBANK_TETO is not set");
  const auto bank = vb::load_voicebank(fs::path(std::u8string(reinterpret_cast<const char8_t*>(env))));
  REQUIRE(bank.has_value());
  const auto song = lvce::lang::compile(R"(
tempo 100;
track vocal {
  part verse {
    note C4 1/4 "さ"; note D4 1/4 "く"; note E4 1/4 "ら"; rest 1/4;
    note C4 1/2 "か"; note G4 1/2 "ー";
  }
}
)");
  REQUIRE_FALSE(song.has_errors());
  TempDir c;
  RenderCache cache(CacheConfig{c.path});
  ToneResampler tone;
  SongRenderOptions o;
  o.plan.resampler_id = "tone";
  const auto r = render_project(song.project, *bank, tone, cache, o);
  CHECK(r.complete());
  CHECK(r.segments == 5);
  CHECK(r.pre_roll_s > 0.1);  // "- さ" has a 112 ms preutterance
  CHECK_THAT(r.audio.duration_s(), WithinAbs(0.6 * 8 + r.pre_roll_s, 0.05));  // 3 quarters + a rest + 2 halves = 8 quarters of 0.6 s at 100 BPM
  CHECK(r.peak > 0.3);
  for (const auto& d : r.diagnostics) CHECK(d.severity != SongDiagnostic::Severity::Error);
}
