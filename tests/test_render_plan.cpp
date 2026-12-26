#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <chrono>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include <lvce/lang/compile.hpp>
#include <lvce/phonemizer/phonemizer.hpp>
#include <lvce/render/plan.hpp>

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
           ("lvce_plan_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + "_" + std::to_string(counter++));
    fs::create_directories(path);
  }
  ~TempDir() {
    std::error_code ec;
    fs::remove_all(path, ec);
  }
};

struct OtoSpec {
  std::string alias;
  double offset = 10, consonant = 50, cutoff = -20, pre = 80, overlap = 30;
  bool create_wav = true;
};

vb::Voicebank make_bank(TempDir& dir, const std::vector<OtoSpec>& specs) {
  std::string oto;
  int i = 0;
  for (const auto& s : specs) {
    const std::string wav = "s" + std::to_string(i++) + ".wav";
    oto += wav + "=" + s.alias + "," + std::to_string(s.offset) + "," + std::to_string(s.consonant) + "," +
           std::to_string(s.cutoff) + "," + std::to_string(s.pre) + "," + std::to_string(s.overlap) + "\n";
    if (s.create_wav) std::ofstream(dir.path / wav, std::ios::binary) << "RIFFfake";
  }
  std::ofstream(dir.path / "oto.ini", std::ios::binary) << oto;
  auto bank = vb::load_voicebank(dir.path);
  REQUIRE(bank.has_value());
  return std::move(*bank);
}

ph::PhonemeEvent ev(const vb::Voicebank& bank, const std::string& alias, std::int64_t start, std::int64_t dur, int midi = 60,
                    std::uint32_t index = 0) {
  static std::uint64_t counter = 1;
  ph::PhonemeEvent e;
  e.note = core::EventIdentity::from_source(core::SyntaxNodeId{counter++});
  e.index = index;
  e.midi_note = midi;
  e.start = core::Ticks{start};
  e.duration = core::Ticks{dur};
  if (!alias.empty()) {
    e.symbol = alias;
    e.alias = alias;
    const auto& refs = bank.lookup(alias);
    if (!refs.empty()) e.entry = refs.front();
  }
  return e;
}

core::TempoMap tempo120() { return *core::TempoMap::create({{core::Ticks{0}, 120.0}}); }

PlanOptions opts() {
  PlanOptions o;
  o.resampler_id = "test-resampler 1.0";
  o.sample_fingerprint = [](const fs::path&) { return std::string("fp"); };
  return o;
}

std::vector<std::string> codes(const RenderPlan& p) {
  std::vector<std::string> v;
  for (const auto& d : p.diagnostics) v.push_back(d.code);
  return v;
}

}  // namespace

TEST_CASE("plan: one isolated phoneme", "[render][plan]") {
  TempDir d;
  const auto bank = make_bank(d, {{"あ", 10, 50, -20, 80, 30}});
  // Onset at 1 s (960 ticks), half a second long, nothing around it.
  const auto plan = plan_render(tempo120(), std::vector{ev(bank, "あ", 960, 480, 64)}, bank, opts());
  REQUIRE(plan.segments.size() == 1);
  const auto& s = plan.segments[0];
  CHECK_THAT(s.onset_s, WithinAbs(1.0, 1e-9));
  CHECK_THAT(s.start_s, WithinAbs(0.92, 1e-9));    // onset - preutterance
  CHECK_THAT(s.audible_s, WithinAbs(0.58, 1e-9));  // preutterance + length
  CHECK_THAT(s.end_s(), WithinAbs(1.5, 1e-9));     // exactly the end of the note
  CHECK_THAT(s.fade_in_s, WithinAbs(0.005, 1e-9));   // after silence: the default short fade
  CHECK_THAT(s.fade_out_s, WithinAbs(0.010, 1e-9));
  CHECK_FALSE(s.follows_previous);
  CHECK_FALSE(s.precedes_next);
  CHECK(s.alias == "あ");
  CHECK(plan.pre_roll_s == 0.0);
  CHECK_THAT(plan.end_s, WithinAbs(1.5, 1e-9));
  CHECK(plan.diagnostics.empty());

  const auto& r = s.request;
  CHECK(r.input_wav == d.path / "s0.wav");
  CHECK(r.output_wav.empty());  // the executor chooses it
  CHECK(r.midi_note == 64);
  CHECK(r.offset_ms == 10);
  CHECK(r.consonant_ms == 50);
  CHECK(r.cutoff_ms == -20);  // a negative cutoff is passed through unchanged
  CHECK(r.tempo_bpm == 120.0);
  CHECK(r.velocity == 100.0);
  CHECK(r.length_ms == 600.0);  // 580 rounded up to the 50 ms granularity
  CHECK(r.flags.empty());
}

TEST_CASE("plan: every request carries a flat pitch curve covering its length", "[render][plan]") {
  TempDir d;
  const auto bank = make_bank(d, {{"あ", 0, 50, 0, 80, 30}});
  // 120 BPM: 192 points per second. The request is 600 ms, so at least ceil(0.6 * 192) + 2 = 118.
  const auto plan = plan_render(tempo120(), std::vector{ev(bank, "あ", 960, 480)}, bank, opts());
  REQUIRE(plan.segments.size() == 1);
  const auto& r = plan.segments[0].request;
  CHECK(r.pitch_bend_cents.size() == 118);
  for (const int c : r.pitch_bend_cents) CHECK(c == 0);
  // and it survives encoding into the command line as a real, non-empty pitch string
  ResamplerRequest req = r;
  req.output_wav = "o.wav";
  const auto args = resampler_args(req);
  REQUIRE(args.has_value());
  CHECK(args->back().size() == 118 * 2);
  CHECK(args->back().find_first_not_of('A') == std::string::npos);  // zero cents encodes as "AA"
  CHECK(plan.segments[0].key.canonical.find("bend=flat/118") != std::string::npos);

  SECTION("a slower tempo needs fewer points per second, a longer note more points") {
    const auto slow = *core::TempoMap::create({{core::Ticks{0}, 60.0}});
    const auto p1 = plan_render(slow, std::vector{ev(bank, "あ", 0, 480)}, bank, opts());
    CHECK(p1.segments.at(0).request.pitch_bend_cents.size() == static_cast<std::size_t>(std::ceil(1.1 * 96.0 / 1.0)) + 2);  // 1.1 s at 60 BPM
    const auto p2 = plan_render(tempo120(), std::vector{ev(bank, "あ", 0, 1920)}, bank, opts());
    CHECK(p2.segments.at(0).request.pitch_bend_cents.size() > 300);
  }
  SECTION("a very long note is capped, with a note") {
    const auto p = plan_render(tempo120(), std::vector{ev(bank, "あ", 0, 480 * 400)}, bank, opts());  // 200 s
    CHECK(p.segments.at(0).request.pitch_bend_cents.size() == 8000);
    CHECK(codes(p) == std::vector<std::string>{"render.pitch-curve-capped"});
  }
}

TEST_CASE("plan: the first note needs pre-roll", "[render][plan]") {
  TempDir d;
  const auto bank = make_bank(d, {{"あ", 0, 50, 0, 80, 30}});
  const auto plan = plan_render(tempo120(), std::vector{ev(bank, "あ", 0, 480)}, bank, opts());
  REQUIRE(plan.segments.size() == 1);
  CHECK_THAT(plan.segments[0].start_s, WithinAbs(-0.08, 1e-9));
  CHECK_THAT(plan.pre_roll_s, WithinAbs(0.08, 1e-9));
}

TEST_CASE("plan: legato neighbours crossfade exactly", "[render][plan]") {
  TempDir d;
  const auto bank = make_bank(d, {{"あ", 0, 50, 0, 80, 30}, {"か", 0, 50, 0, 60, 20}});
  const auto plan = plan_render(tempo120(), std::vector{ev(bank, "あ", 0, 480), ev(bank, "か", 480, 480)}, bank, opts());
  REQUIRE(plan.segments.size() == 2);
  const auto& a = plan.segments[0];
  const auto& b = plan.segments[1];
  CHECK(a.precedes_next);
  CHECK(b.follows_previous);
  CHECK_FALSE(a.follows_previous);
  CHECK_FALSE(b.precedes_next);
  // B's sample starts 60 ms before the beat; its first 20 ms (its overlap) fade in as A fades out.
  CHECK_THAT(b.start_s, WithinAbs(0.44, 1e-9));
  CHECK_THAT(b.fade_in_s, WithinAbs(0.020, 1e-9));
  CHECK_THAT(a.fade_out_s, WithinAbs(b.fade_in_s, 1e-12));  // the same crossfade seen from both sides
  // A stops exactly when that crossfade ends: nothing is cut short and nothing plays twice.
  CHECK_THAT(a.end_s(), WithinAbs(b.start_s + b.fade_in_s, 1e-9));
  CHECK_THAT(a.audible_s, WithinAbs(0.080 + 0.500 + (0.020 - 0.060), 1e-9));
  // B has nothing after it, so it runs to the end of its note.
  CHECK_THAT(b.end_s(), WithinAbs(1.0, 1e-9));
}

TEST_CASE("plan: a rest breaks the crossfade", "[render][plan]") {
  TempDir d;
  const auto bank = make_bank(d, {{"あ", 0, 50, 0, 80, 30}, {"か", 0, 50, 0, 60, 20}});
  const auto plan = plan_render(tempo120(), std::vector{ev(bank, "あ", 0, 480), ev(bank, "か", 960, 480)}, bank, opts());
  REQUIRE(plan.segments.size() == 2);
  CHECK_FALSE(plan.segments[0].precedes_next);
  CHECK_FALSE(plan.segments[1].follows_previous);
  CHECK_THAT(plan.segments[0].end_s(), WithinAbs(0.5, 1e-9));  // runs to its own note end
  CHECK_THAT(plan.segments[1].fade_in_s, WithinAbs(0.005, 1e-9));
  CHECK_THAT(plan.segments[0].fade_out_s, WithinAbs(0.010, 1e-9));
}

TEST_CASE("plan: overlapping notes count as adjacent", "[render][plan]") {
  TempDir d;
  const auto bank = make_bank(d, {{"あ", 0, 50, 0, 80, 30}, {"か", 0, 50, 0, 60, 20}});
  const auto plan = plan_render(tempo120(), std::vector{ev(bank, "あ", 0, 480), ev(bank, "か", 400, 480)}, bank, opts());
  REQUIRE(plan.segments.size() == 2);
  CHECK(plan.segments[0].precedes_next);
  CHECK(plan.segments[1].follows_previous);
}

TEST_CASE("plan: silent phonemes produce no segments and break adjacency", "[render][plan]") {
  TempDir d;
  const auto bank = make_bank(d, {{"あ", 0, 50, 0, 80, 30}, {"か", 0, 50, 0, 60, 20}});
  SECTION("unresolved event") {
    const auto plan = plan_render(tempo120(), std::vector{ev(bank, "あ", 0, 480), ev(bank, "", 480, 480), ev(bank, "か", 960, 480)}, bank, opts());
    REQUIRE(plan.segments.size() == 2);
    CHECK_FALSE(plan.segments[0].precedes_next);
    CHECK_FALSE(plan.segments[1].follows_previous);
    CHECK(plan.diagnostics.empty());  // the phonemizer already reported it
  }
  SECTION("missing sample file") {
    TempDir d2;
    const auto b2 = make_bank(d2, {{"あ", 0, 50, 0, 80, 30, false}, {"か", 0, 50, 0, 60, 20}});
    const auto plan = plan_render(tempo120(), std::vector{ev(b2, "あ", 0, 480), ev(b2, "か", 480, 480)}, b2, opts());
    REQUIRE(plan.segments.size() == 1);
    CHECK(plan.segments[0].alias == "か");
    CHECK_FALSE(plan.segments[0].follows_previous);
    REQUIRE(codes(plan) == std::vector<std::string>{"render.sample-missing"});
    CHECK(plan.diagnostics[0].message.find("s0.wav") != std::string::npos);
  }
  SECTION("a zero-length event") {
    CHECK(plan_render(tempo120(), std::vector{ev(bank, "あ", 0, 0)}, bank, opts()).segments.empty());
  }
  SECTION("no events") {
    const auto plan = plan_render(tempo120(), {}, bank, opts());
    CHECK(plan.segments.empty());
    CHECK(plan.pre_roll_s == 0.0);
    CHECK(plan.end_s == 0.0);
  }
}

TEST_CASE("plan: a long preutterance is shortened on a short previous note", "[render][plan]") {
  TempDir d;
  const auto bank = make_bank(d, {{"あ", 0, 50, 0, 20, 0}, {"か", 0, 50, 0, 100, 0}});
  // A is 48 ticks (50 ms); B's preutterance (100 ms) reaches back past A's onset.
  const auto plan = plan_render(tempo120(), std::vector{ev(bank, "あ", 0, 48), ev(bank, "か", 48, 480)}, bank, opts());
  REQUIRE(plan.segments.size() == 2);
  // B may take half of A (25 ms): its preutterance shrinks and the sample's first 75 ms are skipped.
  CHECK(codes(plan).empty());
  CHECK_THAT(plan.segments[1].onset_s - plan.segments[1].start_s, WithinAbs(0.025, 1e-9));
  CHECK_THAT(plan.segments[1].request.offset_ms, WithinAbs(75.0, 1e-9));
  CHECK_THAT(plan.segments[0].audible_s, WithinAbs(0.020 + 0.025, 1e-9));
  // After a rest there is nothing to take from, so nothing is shortened.
  const auto apart = plan_render(tempo120(), std::vector{ev(bank, "あ", 0, 48), ev(bank, "か", 480, 480)}, bank, opts());
  CHECK(apart.segments[1].request.offset_ms == 0.0);
}

TEST_CASE("plan: lengths follow the tempo map", "[render][plan]") {
  TempDir d;
  const auto bank = make_bank(d, {{"あ", 0, 50, 0, 0, 0}});
  const auto tempo = *core::TempoMap::create({{core::Ticks{0}, 120.0}, {core::Ticks{480}, 60.0}});
  const auto plan = plan_render(tempo, std::vector{ev(bank, "あ", 480, 480)}, bank, opts());
  REQUIRE(plan.segments.size() == 1);
  CHECK_THAT(plan.segments[0].onset_s, WithinAbs(0.5, 1e-9));
  CHECK_THAT(plan.segments[0].audible_s, WithinAbs(1.0, 1e-9));  // a quarter at 60 BPM
  CHECK(plan.segments[0].request.tempo_bpm == 60.0);
  CHECK(plan.segments[0].request.length_ms == 1000.0);
}

TEST_CASE("plan: requested length rounds up to the granularity", "[render][plan]") {
  TempDir d;
  const auto bank = make_bank(d, {{"あ", 0, 50, 0, 80, 0}});
  auto length = [&](double granularity, std::int64_t ticks) {
    auto o = opts();
    o.request_granularity_ms = granularity;
    return plan_render(tempo120(), std::vector{ev(bank, "あ", 960, ticks)}, bank, o).segments.at(0).request.length_ms;
  };
  CHECK(length(50, 480) == 600);   // 580 -> 600
  CHECK(length(50, 576) == 700);   // 80 + 600 = 680 -> 700
  CHECK(length(10, 480) == 580);
  CHECK(length(0, 480) >= 580);    // a nonsensical granularity does not break anything
  // 600 ms exactly stays 600, not 650.
  TempDir d2;
  const auto bank2 = make_bank(d2, {{"あ", 0, 50, 0, 100, 0}});
  CHECK(plan_render(tempo120(), std::vector{ev(bank2, "あ", 960, 480)}, bank2, opts()).segments.at(0).request.length_ms == 600);
}

TEST_CASE("plan: events may arrive in any order", "[render][plan]") {
  TempDir d;
  const auto bank = make_bank(d, {{"あ", 0, 50, 0, 80, 30}, {"か", 0, 50, 0, 60, 20}});
  const auto plan = plan_render(tempo120(), std::vector{ev(bank, "か", 480, 480), ev(bank, "あ", 0, 480)}, bank, opts());
  REQUIRE(plan.segments.size() == 2);
  CHECK(plan.segments[0].alias == "あ");
  CHECK(plan.segments[0].precedes_next);
}

TEST_CASE("plan: a negative preutterance is clamped", "[render][plan]") {
  TempDir d;
  const auto bank = make_bank(d, {{"あ", 0, 50, 0, -30, 20}});
  const auto plan = plan_render(tempo120(), std::vector{ev(bank, "あ", 480, 480)}, bank, opts());
  REQUIRE(plan.segments.size() == 1);
  CHECK(codes(plan) == std::vector<std::string>{"render.negative-preutterance"});
  CHECK(plan.diagnostics[0].severity == PlanDiagnostic::Severity::Note);
  CHECK_THAT(plan.segments[0].start_s, WithinAbs(0.5, 1e-9));  // treated as preutterance 0
}

TEST_CASE("plan: a negative overlap is a gap, not a crossfade", "[render][plan]") {
  TempDir d;
  // B is a plosive-like entry with overlap -10 ms, as in real banks.
  const auto bank = make_bank(d, {{"あ", 0, 50, 0, 80, 30}, {"か", 0, 50, 0, 60, -10}});
  const auto plan = plan_render(tempo120(), std::vector{ev(bank, "あ", 0, 480), ev(bank, "か", 480, 480)}, bank, opts());
  REQUIRE(plan.segments.size() == 2);
  CHECK(plan.diagnostics.empty());  // normal data, not a problem
  const auto& a = plan.segments[0];
  const auto& b = plan.segments[1];
  CHECK(a.precedes_next);
  CHECK(b.follows_previous);
  CHECK_THAT(b.start_s, WithinAbs(0.44, 1e-9));
  // A ends 10 ms before B begins.
  CHECK_THAT(a.end_s(), WithinAbs(b.start_s - 0.010, 1e-9));
  CHECK_THAT(a.audible_s, WithinAbs(0.080 + 0.500 + (-0.010 - 0.060), 1e-9));
  // No crossfade: both sides use the short defaults.
  CHECK_THAT(b.fade_in_s, WithinAbs(0.005, 1e-9));
  CHECK_THAT(a.fade_out_s, WithinAbs(0.010, 1e-9));
}

TEST_CASE("plan: cache keys cover what changes the audio, and only that", "[render][plan][cache]") {
  TempDir d;
  const auto bank = make_bank(d, {{"あ", 0, 50, 0, 80, 30}, {"か", 0, 50, 0, 60, 20}});
  auto key = [&](const PlanOptions& o, const std::string& alias = "あ", std::int64_t start = 960, std::int64_t dur = 480, int midi = 60) {
    return plan_render(tempo120(), std::vector{ev(bank, alias, start, dur, midi)}, bank, o).segments.at(0).key;
  };
  const auto base = key(opts());

  SECTION("stable and well formed") {
    CHECK(key(opts()) == base);
    CHECK(key(opts()).hash == base.hash);
    CHECK(base.filename_stem().size() == 16);
    CHECK(base.filename_stem().find_first_not_of("0123456789abcdef") == std::string::npos);
    CHECK(base.canonical.find("alias=あ") != std::string::npos);
  }
  SECTION("things that change the rendered audio change the key") {
    auto o = opts();
    o.resampler_id = "other 2.0";
    CHECK_FALSE(key(o) == base);
    o = opts();
    o.sample_rate = 48000;
    CHECK_FALSE(key(o) == base);
    o = opts();
    o.flags = "g+5";
    CHECK_FALSE(key(o) == base);
    o = opts();
    o.sample_fingerprint = [](const fs::path&) { return std::string("changed"); };
    CHECK_FALSE(key(o) == base);
    CHECK_FALSE(key(opts(), "か") == base);
    CHECK_FALSE(key(opts(), "あ", 960, 480, 61) == base);   // pitch
    CHECK_FALSE(key(opts(), "あ", 960, 960) == base);       // a longer request
  }
  SECTION("only placement changes leave the key alone") {
    CHECK(key(opts(), "あ", 0, 480) == base);        // the note moved in time
    CHECK(key(opts(), "あ", 4800, 480) == base);
    CHECK(key(opts(), "あ", 960, 470) == base);      // 570 ms still rounds to the same 600 ms request
  }
  SECTION("a tempo change is a different render") {
    const auto fast = *core::TempoMap::create({{core::Ticks{0}, 90.0}});
    const auto k = plan_render(fast, std::vector{ev(bank, "あ", 960, 480)}, bank, opts()).segments.at(0).key;
    CHECK_FALSE(k == base);
  }
  SECTION("oto timing used by the resampler counts, placement-only fields do not") {
    TempDir d2;
    const auto b2 = make_bank(d2, {{"あ", 0, 50, 0, 85, 10}});  // different preutterance/overlap, same offset/consonant/cutoff
    const auto k = plan_render(tempo120(), std::vector{ev(b2, "あ", 960, 480)}, b2, opts()).segments.at(0).key;
    CHECK(k == base);  // 85 + 500 = 585 -> 600, the same request
    TempDir d3;
    const auto b3 = make_bank(d3, {{"あ", 5, 50, 0, 80, 30}});  // a different offset
    CHECK_FALSE(plan_render(tempo120(), std::vector{ev(b3, "あ", 960, 480)}, b3, opts()).segments.at(0).key == base);
    TempDir d4;
    const auto b4 = make_bank(d4, {{"あ", 0, 60, 0, 80, 30}});  // a different consonant
    CHECK_FALSE(plan_render(tempo120(), std::vector{ev(b4, "あ", 960, 480)}, b4, opts()).segments.at(0).key == base);
  }
  SECTION("distinct jobs get distinct file names") {
    std::set<std::string> stems;
    for (const int midi : {60, 61, 62, 63, 64, 65, 66, 67}) stems.insert(key(opts(), "あ", 960, 480, midi).filename_stem());
    CHECK(stems.size() == 8);
  }
}

TEST_CASE("default sample fingerprint follows the file and its frq", "[render][plan][cache]") {
  TempDir d;
  const auto wav = d.path / "a.wav";
  std::ofstream(wav, std::ios::binary) << "1234";
  const auto f1 = default_sample_fingerprint(wav);
  CHECK(default_sample_fingerprint(wav) == f1);
  std::ofstream(wav, std::ios::binary) << "12345678";
  const auto f2 = default_sample_fingerprint(wav);
  CHECK(f2 != f1);                                   // the size changed
  std::ofstream(d.path / "a_wav.frq", std::ios::binary) << "frq";
  CHECK(default_sample_fingerprint(wav) != f2);      // the f0 analysis appeared
  CHECK(default_sample_fingerprint(d.path / "missing.wav").find("absent") != std::string::npos);
}

TEST_CASE("plan: invariants hold for arbitrary events", "[render][plan]") {
  std::uint64_t state = 0xC0FFEE1234567890ULL;
  auto next = [&] {
    state = state * 6364136223846793005ULL + 1442695040888963407ULL;
    return static_cast<std::uint32_t>(state >> 33);
  };
  TempDir d;
  std::vector<OtoSpec> specs;
  for (int i = 0; i < 6; ++i) {
    OtoSpec s;
    s.alias = "a" + std::to_string(i);
    s.offset = static_cast<double>(next() % 50);
    s.consonant = static_cast<double>(next() % 200);
    s.cutoff = next() % 2 == 0 ? 0.0 : -static_cast<double>(next() % 100);
    s.pre = static_cast<double>(next() % 300) - 20.0;
    s.overlap = static_cast<double>(next() % 200) - 10.0;
    s.create_wav = next() % 5 != 0;
    specs.push_back(s);
  }
  const auto bank = make_bank(d, specs);
  for (int round = 0; round < 1000; ++round) {
    std::vector<ph::PhonemeEvent> events;
    std::int64_t t = 0;
    const auto count = next() % 8;
    for (std::uint32_t i = 0; i < count; ++i) {
      const std::int64_t dur = static_cast<std::int64_t>(next() % 1000);
      const auto alias = next() % 7 == 0 ? std::string() : "a" + std::to_string(next() % 6);
      events.push_back(ev(bank, alias, t + static_cast<std::int64_t>(next() % 3) * 50, dur, static_cast<int>(next() % 128)));
      t += dur;
    }
    auto o = opts();
    o.request_granularity_ms = static_cast<double>(1 + next() % 100);
    INFO("round " << round);
    const auto plan = plan_render(tempo120(), events, bank, o);
    CHECK(plan.pre_roll_s >= 0);
    for (const auto& s : plan.segments) {
      CHECK(std::isfinite(s.start_s));
      CHECK(s.audible_s > 0);
      CHECK(s.fade_in_s >= 0);
      CHECK(s.fade_out_s >= 0);
      CHECK(s.fade_in_s <= s.audible_s + 1e-12);
      CHECK(s.fade_out_s <= s.audible_s + 1e-12);
      CHECK(s.request.length_ms >= s.audible_s * 1000.0 - 1e-6);  // never asks for less than will be used
      CHECK(std::fmod(s.request.length_ms, o.request_granularity_ms) < 1e-6);
      CHECK(s.start_s >= -plan.pre_roll_s - 1e-12);
      CHECK(s.end_s() <= plan.end_s + 1e-12);
      CHECK_FALSE(s.key.canonical.empty());
    }
    for (std::size_t i = 1; i < plan.segments.size(); ++i) CHECK(plan.segments[i - 1].onset_s <= plan.segments[i].onset_s + 1e-12);
  }
}

// Opt-in: LVCE source -> project -> phonemes -> render plan against the real Kasane Teto bank.
// Set LVCE_TEST_VOICEBANK_TETO to the installed folder.
TEST_CASE("plan: a real song against the real bank", "[render][plan][real-bank]") {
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
  const auto in = ph::collect_notes(song.project.tracks.at(0));
  const auto phon = ph::make_phonemizer("ja-cv")->phonemize(in, *bank);
  REQUIRE(phon.diagnostics.empty());
  PlanOptions o;
  o.resampler_id = "real-bank-test";
  const auto plan = plan_render(song.project.tempo, phon.events, *bank, o);
  CHECK(plan.diagnostics.empty());  // the bank's -10 ms overlaps are normal and not reported
  REQUIRE(plan.segments.size() == phon.events.size());
  for (const auto& s : plan.segments) {
    INFO("alias " << s.alias);
    CHECK(fs::exists(s.request.input_wav));
    CHECK(s.audible_s > 0);
    CHECK(s.start_s <= s.onset_s);
  }
  CHECK(plan.pre_roll_s > 0);  // the first note's preutterance reaches before time zero
  CHECK(plan.segments[0].follows_previous == false);
  CHECK(plan.segments[1].follows_previous);   // さ く are legato
  CHECK(plan.segments[3].follows_previous == false);  // after the rest
}

TEST_CASE("plan: touching notes glide, and both segments read the same pitch line", "[render][plan]") {
  TempDir d;
  const auto bank = make_bank(d, {{"あ", 10, 50, -20, 80, 30}});
  // C4 from 1.0 s to 1.5 s, then G4; 120 BPM is 192 pitch points per second.
  const auto plan = plan_render(tempo120(), std::vector{ev(bank, "あ", 960, 480, 60), ev(bank, "あ", 1440, 480, 67)}, bank, opts());
  REQUIRE(plan.segments.size() == 2);
  const auto at = [&](std::size_t seg, double t) {
    const auto& s = plan.segments[seg];
    const auto i = static_cast<std::size_t>(std::llround((t - s.start_s) * 192.0));
    REQUIRE(i < s.request.pitch_bend_cents.size());
    return s.request.pitch_bend_cents[i];
  };
  CHECK(at(0, 1.2) == 0);
  CHECK(at(1, 1.42) == -700);  // in its preutterance the second note still sounds the first pitch
  CHECK(at(1, 1.7) == 0);
  CHECK(std::abs(at(1, 1.5) + 350) < 40);  // halfway, to within half a point
  CHECK(at(0, 1.47) > 0);  // already leaving C4
  CHECK(std::abs((at(0, 1.47) + 6000) - (at(1, 1.47) + 6700)) < 30);  // same pitch, to within one point
  CHECK(plan.segments[1].key.canonical.find("bend=-700,") != std::string::npos);
}

TEST_CASE("plan: no glide across a rest, at the same pitch, or when turned off", "[render][plan]") {
  TempDir d;
  const auto bank = make_bank(d, {{"あ", 10, 50, -20, 80, 30}});
  const auto flat = [](const RenderPlan& p) {
    for (const auto& s : p.segments)
      for (const int c : s.request.pitch_bend_cents)
        if (c != 0) return false;
    return !p.segments.empty();
  };
  CHECK(flat(plan_render(tempo120(), std::vector{ev(bank, "あ", 0, 480, 60), ev(bank, "あ", 960, 480, 67)}, bank, opts())));
  CHECK(flat(plan_render(tempo120(), std::vector{ev(bank, "あ", 0, 480, 60), ev(bank, "あ", 480, 480, 60)}, bank, opts())));
  auto off = opts();
  off.portamento_ms = 0;
  CHECK(flat(plan_render(tempo120(), std::vector{ev(bank, "あ", 0, 480, 60), ev(bank, "あ", 480, 480, 67)}, bank, off)));
}

TEST_CASE("plan: a glide wider than the pitch format is limited and reported", "[render][plan]") {
  TempDir d;
  const auto bank = make_bank(d, {{"あ", 10, 50, -20, 80, 30}});
  const auto plan = plan_render(tempo120(), std::vector{ev(bank, "あ", 0, 480, 36), ev(bank, "あ", 480, 480, 72)}, bank, opts());
  CHECK(plan.segments[1].request.pitch_bend_cents.front() == -2048);
  const auto c = codes(plan);
  CHECK(std::find(c.begin(), c.end(), "render.pitch-bend-clamped") != c.end());
}

TEST_CASE("plan: vibrato starts after its delay and stays within its depth", "[render][plan][vibrato]") {
  TempDir d;
  const auto bank = make_bank(d, {{"あ", 10, 50, -20, 80, 30}});
  auto e = ev(bank, "あ", 0, 1920, 60);  // 2 s
  e.vibrato = core::Vibrato{40, 5, 0.5};
  const auto plan = plan_render(tempo120(), std::vector{e}, bank, opts());
  const auto& s = plan.segments[0];
  int highest = 0, lowest = 0;
  for (std::size_t i = 0; i < s.request.pitch_bend_cents.size(); ++i) {
    const double t = s.start_s + static_cast<double>(i) / 192.0;
    const int c = s.request.pitch_bend_cents[i];
    if (t < 0.5 || t >= 2.0) CHECK(c == 0);
    highest = std::max(highest, c);
    lowest = std::min(lowest, c);
  }
  CHECK(highest >= 38);
  CHECK(highest <= 40);
  CHECK(lowest <= -38);
  CHECK(lowest >= -40);
}

TEST_CASE("plan: velocity and flags reach the request; volume becomes mix gain", "[render][plan][expression]") {
  TempDir d;
  const auto bank = make_bank(d, {{"あ", 10, 50, -20, 80, 30}});
  auto options = opts();
  options.flags = "B0";
  const auto plain = plan_render(tempo120(), std::vector{ev(bank, "あ", 960, 480)}, bank, options);
  auto e = ev(bank, "あ", 960, 480);
  e.expression = {70, 200, "g+3"};
  const auto plan = plan_render(tempo120(), std::vector{e}, bank, options);
  const auto& s = plan.segments[0];
  CHECK(s.request.volume == 100);
  CHECK_THAT(s.gain, WithinAbs(0.7, 1e-12));
  auto quiet = e;
  quiet.expression.volume = 1;
  CHECK(plan_render(tempo120(), std::vector{quiet}, bank, options).segments[0].key == s.key);  // no re-render
  CHECK(s.request.velocity == 200);
  CHECK(s.request.flags == "g+3");
  CHECK_THAT(s.start_s, WithinAbs(1.0 - 0.040, 1e-9));  // velocity 200 halves the preutterance
  CHECK(plain.segments[0].request.flags == "B0");
  CHECK_FALSE(plain.segments[0].key == s.key);
}
