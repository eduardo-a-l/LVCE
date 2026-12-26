#include <catch2/catch_test_macros.hpp>

#include <set>
#include <stop_token>
#include <string>
#include <vector>

#include <lvce/lang/compile.hpp>
#include <lvce/lang/eval.hpp>
#include <lvce/lang/parser.hpp>

using namespace lvce::lang;
namespace core = lvce::core;

namespace {

CompileResult ok(std::string_view src, const EvalOptions& opt = {}) {
  auto r = compile(src, opt);
  INFO("source: " << src);
  for (const auto& d : r.diagnostics) INFO("diagnostic: " << d.code << ": " << d.message);
  REQUIRE_FALSE(r.has_errors());
  REQUIRE(r.evaluated);
  return r;
}

std::vector<std::string> codes(std::string_view src, const EvalOptions& opt = {}) {
  std::vector<std::string> v;
  for (const auto& d : compile(src, opt).diagnostics) v.push_back(d.code);
  return v;
}

using V = std::vector<std::string>;

const core::Part& first_part(const CompileResult& r) { return r.project.tracks.at(0).parts.at(0); }
std::vector<int> pitches(const core::Part& p) {
  std::vector<int> v;
  for (const auto& n : p.notes) v.push_back(n.midi_note);
  return v;
}
std::string in_part(std::string_view body) { return "track t { part p { " + std::string(body) + " } }"; }

}  // namespace

TEST_CASE("eval: a simple song becomes a project", "[lang][eval]") {
  const auto r = ok(R"(
tempo 100;
track vocal {
  voice("TETO");
  part verse {
    note C4 1/4 "あ";
    note D4 1/8 "い";
    rest 1/8;
    note E4 1/2;
  }
}
)");
  REQUIRE(r.project.tracks.size() == 1);
  const auto& track = r.project.tracks[0];
  CHECK(track.name == "vocal");
  CHECK(track.voicebank_id == "TETO");
  REQUIRE(track.parts.size() == 1);
  const auto& part = track.parts[0];
  CHECK(part.name == "verse");
  CHECK(part.start.value == 0);
  REQUIRE(part.notes.size() == 3);
  CHECK(part.notes[0].midi_note == 60);
  CHECK(part.notes[0].start.value == 0);
  CHECK(part.notes[0].duration.value == 480);
  CHECK(part.notes[0].lyric == "あ");
  CHECK(part.notes[1].midi_note == 62);
  CHECK(part.notes[1].start.value == 480);
  CHECK(part.notes[1].duration.value == 240);
  CHECK(part.notes[2].start.value == 480 + 240 + 240);  // the rest advanced the cursor
  CHECK(part.notes[2].duration.value == 960);
  CHECK(part.notes[2].lyric.empty());
  CHECK(part.duration.value == 480 + 240 + 240 + 960);
  CHECK(r.project.tempo.bpm_at(core::Ticks{0}) == 100.0);
  CHECK(r.completed);
  CHECK(core::validate(r.project).empty());
}

TEST_CASE("eval: durations are exact fractions of a whole note", "[lang][eval]") {
  auto dur = [](std::string_view d) {
    const auto r = ok(in_part("note C4 " + std::string(d) + ";"));
    return first_part(r).notes.at(0).duration.value;
  };
  CHECK(dur("1") == 1920);
  CHECK(dur("2") == 3840);
  CHECK(dur("1/2") == 960);
  CHECK(dur("1/4") == 480);
  CHECK(dur("3/8") == 720);
  CHECK(dur("1/16") == 120);
  CHECK(dur("1/3") == 640);    // triplet-friendly
  CHECK(dur("1/12") == 160);
  CHECK(dur("1/5") == 384);
  CHECK(dur("1/4 + 1/4") == 960);
  CHECK(dur("2/4") == 960);    // reduced: same as 1/2
  CHECK(codes(in_part("note C4 1/7;")) == V{"eval.duration-not-on-tick"});
  CHECK(codes(in_part("note C4 1/256;")) == V{"eval.duration-not-on-tick"});
  CHECK(codes(in_part("let d = 0; note C4 d;")) == V{"eval.invalid-duration"});
  CHECK(codes(in_part("note C4 1000000000000;")) == V{"eval.time-overflow"});
}

TEST_CASE("eval: parts, sections and tracks are laid out in time", "[lang][eval]") {
  const auto r = ok(R"(
track a {
  part p1 { note C4 1/4; note C4 1/4; }
  section chorus {
    part p2 { rest 1/2; }
    part p3 { note D4 1/4; }
  }
  part p4 { note E4 1/4; }
}
track b { part q { note G4 1/4; } }
)");
  REQUIRE(r.project.tracks.size() == 2);
  const auto& parts = r.project.tracks[0].parts;
  REQUIRE(parts.size() == 4);
  CHECK(parts[0].name == "p1");
  CHECK(parts[0].start.value == 0);
  CHECK(parts[0].duration.value == 960);
  CHECK(parts[1].name == "chorus/p2");
  CHECK(parts[1].start.value == 960);
  CHECK(parts[1].duration.value == 960);
  CHECK(parts[1].notes.empty());
  CHECK(parts[2].name == "chorus/p3");
  CHECK(parts[2].start.value == 1920);
  CHECK(parts[3].name == "p4");
  CHECK(parts[3].start.value == 2400);
  CHECK(r.project.tracks[1].parts[0].start.value == 0);  // tracks run in parallel
}

TEST_CASE("eval: tempo and meter maps", "[lang][eval]") {
  SECTION("defaults") {
    const auto r = ok("");
    CHECK(r.project.tempo.bpm_at(core::Ticks{0}) == 120.0);
    CHECK(r.project.meter.signature_at_bar(0) == core::TimeSignature{4, 4});
  }
  SECTION("top level sets the initial value") {
    const auto r = ok("tempo 90; meter 3/4;");
    CHECK(r.project.tempo.changes().size() == 1);
    CHECK(r.project.tempo.bpm_at(core::Ticks{0}) == 90.0);
    CHECK(r.project.meter.signature_at_bar(0) == core::TimeSignature{3, 4});
  }
  SECTION("changes inside a part land at the current position") {
    const auto r = ok(in_part("rest 1; tempo 90; rest 1; tempo 60.5; rest 1;"));
    const auto& c = r.project.tempo.changes();
    REQUIRE(c.size() == 3);
    CHECK(c[0].at.value == 0);
    CHECK(c[0].bpm == 120.0);  // the default before the first explicit change
    CHECK(c[1].at.value == 1920);
    CHECK(c[1].bpm == 90.0);
    CHECK(c[2].at.value == 3840);
    CHECK(c[2].bpm == 60.5);
  }
  SECTION("changes between parts use the track position") {
    const auto r = ok("track t { part a { rest 1; } tempo 80; part b { rest 1; } }");
    REQUIRE(r.project.tempo.changes().size() == 2);
    CHECK(r.project.tempo.changes()[1].at.value == 1920);
  }
  SECTION("tracks contribute to one project-wide map, in time order") {
    const auto r = ok("track a { part p { rest 2; tempo 70; } } track b { part p { rest 1; tempo 90; } }");
    const auto& c = r.project.tempo.changes();
    REQUIRE(c.size() == 3);
    CHECK(c[1].at.value == 1920);
    CHECK(c[1].bpm == 90.0);
    CHECK(c[2].at.value == 3840);
    CHECK(c[2].bpm == 70.0);
  }
  SECTION("meter changes must be on a bar line") {
    const auto r = ok("meter 3/4; track t { part p { rest 3/4; meter 4/4; rest 1; } }");
    const auto& c = r.project.meter.changes();
    REQUIRE(c.size() == 2);
    CHECK(c[0].signature == core::TimeSignature{3, 4});
    CHECK(c[1].bar == 1);
    CHECK(c[1].signature == core::TimeSignature{4, 4});
    CHECK(codes(in_part("rest 1/4; meter 3/4;")) == V{"eval.meter-not-on-barline"});
  }
  SECTION("conflicts are reported, equal repeats are fine") {
    CHECK(codes("tempo 100; tempo 90;") == V{"eval.tempo-conflict"});
    CHECK(codes("tempo 100; tempo 100;").empty());
    CHECK(codes("meter 3/4; meter 4/4;") == V{"eval.meter-conflict"});
    CHECK(codes("meter 3/4; meter 3/4;").empty());
  }
  SECTION("a tempo computed from a variable is checked at run time") {
    CHECK(codes("let t = 0; tempo t;") == V{"eval.invalid-tempo"});
    CHECK(codes("let t = 2000; tempo t;") == V{"eval.invalid-tempo"});
  }
}

TEST_CASE("eval: loops expand into events with provenance", "[lang][eval]") {
  const auto r = ok(in_part("for i in 0..4 { note 60 + i 1/4; }"));
  const auto& notes = first_part(r).notes;
  REQUIRE(notes.size() == 4);
  for (std::size_t i = 0; i < 4; ++i) {
    CHECK(notes[i].midi_note == 60 + static_cast<int>(i));
    CHECK(notes[i].start.value == static_cast<std::int64_t>(i) * 480);
    CHECK(notes[i].provenance.origin == core::Provenance::Origin::Generated);
    CHECK(notes[i].provenance.generator == "for i");
    CHECK(notes[i].identity.path == std::vector<std::uint32_t>{static_cast<std::uint32_t>(i)});
    CHECK(notes[i].identity.node == notes[0].identity.node);  // the same source statement
  }
  CHECK(core::validate(r.project).empty());
}

TEST_CASE("eval: control flow", "[lang][eval]") {
  auto p = [](std::string_view body) { return pitches(first_part(ok(in_part(body)))); };
  CHECK(p("for i in 0..=3 { note 60 + i 1/4; }") == std::vector<int>{60, 61, 62, 63});
  CHECK(p("for i in 3..3 { note 60 1/4; }").empty());
  CHECK(p("for i in 5..2 { note 60 1/4; }").empty());
  CHECK(p("for x in [10, 20, 30] { note 40 + x 1/4; }") == std::vector<int>{50, 60, 70});
  CHECK(p("let i = 0; while i < 3 { note 60 + i 1/4; i += 1; }") == std::vector<int>{60, 61, 62});
  CHECK(p("for i in 0..10 { if i == 3 { break; } note 60 + i 1/4; }") == std::vector<int>{60, 61, 62});
  CHECK(p("for i in 0..5 { if i % 2 == 0 { continue; } note 60 + i 1/4; }") == std::vector<int>{61, 63});
  CHECK(p("if 1 < 2 { note 60 1/4; } else { note 70 1/4; }") == std::vector<int>{60});
  CHECK(p("if 1 > 2 { note 60 1/4; } else if 2 > 1 { note 65 1/4; } else { note 70 1/4; }") == std::vector<int>{65});
  CHECK(p("for i in 0..2 { for j in 0..2 { note 60 + i * 10 + j 1/4; } }") == std::vector<int>{60, 61, 70, 71});
  CHECK(p("let a = true; let b = false; if a && !b || false { note 60 1/4; }") == std::vector<int>{60});
  CHECK(p("{ let x = 5; note 60 + x 1/4; }") == std::vector<int>{65});
}

TEST_CASE("eval: functions and patterns", "[lang][eval]") {
  const std::string lib = R"(
fn fib(n: int) -> int { if n < 2 { return n; } return fib(n - 1) + fib(n - 2); }
fn first_over(xs: [int], limit: int) -> int {
  for x in xs { if x > limit { return x; } }
  return -1;
}
fn up(p: note, k: int) -> note { return p + k; }
pattern scale(root: note, n: int) { for i in 0..n { note up(root, i) 1/8; } }
)";
  auto p = [&](std::string_view body) { return pitches(first_part(ok(lib + in_part(body)))); };
  CHECK(p("note 50 + fib(10) 1/4;") == std::vector<int>{105});
  CHECK(p("note 50 + first_over([1, 5, 9], 4) 1/4;") == std::vector<int>{55});
  CHECK(p("note 50 + first_over([1, 2], 4) 1/4;") == std::vector<int>{49});
  CHECK(p("scale(C4, 3); scale(G4, 2);") == std::vector<int>{60, 61, 62, 67, 68});
  CHECK(p("let r = C4; scale(r, 2); note r 1/4;") == std::vector<int>{60, 61, 60});
  SECTION("callees see globals, not the caller's locals") {
    const auto r = ok("let x = 1; fn f() -> int { return x; } track t { part p { let x = 100; note 10 + f() 1/4; } }");
    CHECK(first_part(r).notes[0].midi_note == 11);
  }
  SECTION("a function can use a global declared before it") {
    const auto r = ok("const base = 40; fn f(a: int) -> int { return base + a; } track t { part p { note f(5) 1/4; } }");
    CHECK(first_part(r).notes[0].midi_note == 45);
  }
  SECTION("argument and return coercion follows the declared types") {
    const auto r = ok(R"(
fn half(x: float) -> float { return x / 2; }
fn dur(r: ratio) -> ratio { return r; }
let f: float = 2;
tempo 100 + f ** -1 + half(1);
track t { part p { note C4 dur(1) / 4; } }
)");
    CHECK(r.project.tempo.bpm_at(core::Ticks{0}) == 101.0);  // 100 + 0.5 + 0.5, with no int ** -1 error
    CHECK(first_part(r).notes[0].duration.value == 480);
  }
}

TEST_CASE("eval: lists have value semantics", "[lang][eval]") {
  auto p = [](std::string_view body) { return pitches(first_part(ok(in_part(body)))); };
  CHECK(p("let a = [1, 2]; let b = a; b[0] = 9; note 60 + a[0] 1/4; note 60 + b[0] 1/4;") == std::vector<int>{61, 69});
  CHECK(p("let a = [[1, 2], [3]]; a[0][1] = 7; note 60 + a[0][1] 1/4; note 60 + len(a) 1/4;") == std::vector<int>{67, 62});
  CHECK(p("let a = [1, 2, 3]; a[1] += 10; a[2] *= 2; note 60 + a[1] 1/4; note 60 + a[2] 1/4;") == std::vector<int>{72, 66});
  CHECK(p("let a = [1, 2]; for x in a { a[0] = 50; note 60 + x 1/4; }") == std::vector<int>{61, 62});  // iterates a snapshot
  CHECK(p("note 60 + len(\"あいう\") 1/4;") == std::vector<int>{63});  // length counts characters
  CHECK(p("let a: [int] = []; note 60 + len(a) 1/4;") == std::vector<int>{60});
  CHECK(codes(in_part("let a = [1]; note 60 + a[3] 1/4;")) == V{"eval.index-out-of-range"});
  CHECK(codes(in_part("let a = [1]; a[-1] = 2;")) == V{"eval.index-out-of-range"});
  CHECK(codes(in_part("let a = [[1]]; a[0][5] = 2;")) == V{"eval.index-out-of-range"});
}

TEST_CASE("eval: arithmetic and comparison semantics", "[lang][eval]") {
  auto p = [](std::string_view body) { return pitches(first_part(ok(in_part(body)))); };
  CHECK(p("note 60 + 7 % 3 1/4;") == std::vector<int>{61});
  CHECK(p("note 60 + 2 ** 3 1/4;") == std::vector<int>{68});
  CHECK(p("note C4 + 12 - 2 1/4;") == std::vector<int>{70});
  CHECK(p("note 60 + (E4 - C4) 1/4;") == std::vector<int>{64});
  CHECK(p("if 1/2 == 2/4 { note 60 1/4; }") == std::vector<int>{60});
  CHECK(p("if 1 == 1.0 { note 60 1/4; }") == std::vector<int>{60});
  CHECK(p("if 1/3 < 0.34 { note 60 1/4; }") == std::vector<int>{60});
  CHECK(p("if C4 < D4 && \"a\" < \"b\" { note 60 1/4; }") == std::vector<int>{60});
  CHECK(p("if [1, 2] == [1, 2] && [1] != [2] { note 60 1/4; }") == std::vector<int>{60});
  CHECK(p("if \"a\" + \"b\" == \"ab\" { note 60 1/4; }") == std::vector<int>{60});
  CHECK(p("let z = 0; if false && 1 / z == 0 { note 60 1/4; } else { note 61 1/4; }") == std::vector<int>{61});  // short-circuit
  CHECK(p("let z = 0; if true || 1 / z == 0 { note 60 1/4; }") == std::vector<int>{60});
  CHECK(p("note 60 + -(-3) 1/4;") == std::vector<int>{63});
}

TEST_CASE("eval: identity of generated events", "[lang][eval]") {
  SECTION("explicit ids, with and without loops") {
    const auto r = ok(in_part("@id(\"a\") note C4 1/4; for i in 0..3 { @id(\"n\") note D4 1/4; }"));
    const auto& n = first_part(r).notes;
    REQUIRE(n.size() == 4);
    CHECK(n[0].identity.name == "a");
    CHECK(n[0].identity.path.empty());
    CHECK(n[0].identity.node.value == 0);
    CHECK(n[0].provenance.origin == core::Provenance::Origin::Authored);
    CHECK(n[2].identity.name == "n");
    CHECK(n[2].identity.path == std::vector<std::uint32_t>{1});
    CHECK(core::validate(r.project).empty());
  }
  SECTION("ids are prefixed by named calls, loops and containers") {
    const auto r = ok(R"(
pattern phrase() { @id("n") note C4 1/4; for i in 0..2 { @id("m") note D4 1/4; } }
@id("song") track t {
  part p {
    @id("a") phrase();
    @id("b") phrase();
    @id("loop") for i in 0..2 { @id("x") note E4 1/4; }
  }
}
)");
    std::set<std::string> names;
    for (const auto& n : first_part(r).notes) names.insert(n.identity.name.value_or("?"));
    CHECK(names.count("song/a/n") == 1);
    CHECK(names.count("song/b/m") == 1);
    CHECK(names.count("song/loop/x") == 1);
    CHECK(core::validate(r.project).empty());
  }
  SECTION("a pattern called twice yields distinct identities") {
    const auto r = ok("pattern p() { note C4 1/4; note D4 1/4; } track t { part q { p(); p(); } }");
    const auto& n = first_part(r).notes;
    REQUIRE(n.size() == 4);
    CHECK(n[0].identity.path.size() == 3);
    CHECK(n[0].identity.path[0] == 0xFFFFFFFFU);  // call marker
    CHECK(n[0].identity.path != n[2].identity.path);
    CHECK(n[0].identity.node == n[2].identity.node);
    CHECK(n[0].provenance.generator == "pattern p");
    CHECK(core::validate(r.project).empty());
  }
  SECTION("generator chains nest") {
    const auto r = ok("pattern p() { for i in 0..1 { note C4 1/4; } } track t { part q { p(); } }");
    CHECK(first_part(r).notes[0].provenance.generator == "pattern p > for i");
  }
  SECTION("named identities survive unrelated edits; source-derived ones need not") {
    const std::string body = "@id(\"k\") note C4 1/4; for i in 0..2 { @id(\"n\") note D4 1/4; }";
    const auto a = ok(in_part(body));
    const auto b = ok("let unrelated = 1; let more = 2; " + in_part(body));
    REQUIRE(first_part(a).notes.size() == first_part(b).notes.size());
    for (std::size_t i = 0; i < first_part(a).notes.size(); ++i) {
      CHECK(first_part(a).notes[i].identity == first_part(b).notes[i].identity);
    }
    const auto c = ok(in_part("note C4 1/4;"));
    const auto d = ok("let unrelated = 1; " + in_part("note C4 1/4;"));
    CHECK_FALSE(first_part(c).notes[0].identity == first_part(d).notes[0].identity);  // node ids shifted
  }
  SECTION("overrides attach to explicit ids and report when the target disappears") {
    const auto r = ok(in_part("@id(\"k\") note C4 1/4; note D4 1/4;"));
    core::OverrideSet set;
    set[*core::EventIdentity::named("k")].midi_note = 72;
    set[*core::EventIdentity::named("gone")].midi_note = 40;
    const auto applied = core::apply_overrides(r.project, set);
    CHECK(first_part(r).notes[0].midi_note == 60);  // the evaluated project is untouched
    CHECK(applied.project.tracks[0].parts[0].notes[0].midi_note == 72);
    REQUIRE(applied.diagnostics.size() == 1);
    CHECK(applied.diagnostics[0].kind == core::ModelDiagnostic::Kind::OrphanedOverride);
  }
}

TEST_CASE("eval: provenance records where an event came from", "[lang][eval]") {
  EvalOptions opt;
  opt.file = "songs/a.lvce";
  const auto r = ok("track t {\n  part p {\n    note C4 1/4;\n  }\n}", opt);
  const auto& prov = first_part(r).notes[0].provenance;
  CHECK(prov.origin == core::Provenance::Origin::Authored);
  CHECK(prov.location.file == "songs/a.lvce");
  CHECK(prov.location.line == 3);
  CHECK(prov.location.column == 5);
  CHECK_FALSE(prov.generator.has_value());
}

TEST_CASE("eval: voice and project name", "[lang][eval]") {
  EvalOptions opt;
  opt.project_name = "Demo";
  CHECK(ok("", opt).project.name == "Demo");
  CHECK(ok("track a { voice(\"X\"); } track b { }").project.tracks[1].voicebank_id == std::nullopt);
  CHECK(codes("voice(\"X\");") == V{"eval.voice-outside-track"});
}

TEST_CASE("eval: runtime errors end one top-level statement, not the program", "[lang][eval]") {
  SECTION("a bad track does not stop the next one") {
    const auto r = compile("let p = 120; track a { part x { note p + 50 1/4; } } track b { part y { note 60 1/4; } }");
    REQUIRE(r.evaluated);
    CHECK(r.has_errors());
    REQUIRE(r.diagnostics.size() == 1);
    CHECK(r.diagnostics[0].code == "eval.pitch-out-of-range");
    REQUIRE(r.project.tracks.size() == 2);
    CHECK(r.project.tracks[0].parts[0].notes.empty());
    CHECK(r.project.tracks[1].parts[0].notes.size() == 1);
    CHECK(r.completed);
  }
  SECTION("notes before the error are kept") {
    const auto r = compile(in_part("note 60 1/4; let z = 0; note 61 + 1 % z 1/4; note 62 1/4;"));
    CHECK(codes(in_part("note 60 1/4; let z = 0; note 61 + 1 % z 1/4;")) == V{"eval.division-by-zero"});
    CHECK(first_part(r).notes.size() == 1);
  }
  SECTION("a failed declaration does not cascade") {
    CHECK(codes("let z = 0; let a = 1 % z; let b = a + 1; track t { part p { note 60 + b 1/4; } }") == V{"eval.division-by-zero"});
  }
  SECTION("assorted runtime errors") {
    CHECK(codes("let e = -1; let x = 2 ** e;") == V{"eval.negative-exponent"});
    CHECK(codes("let m = 9223372036854775807; let x = m + 1;") == V{"eval.arithmetic-error"});
    CHECK(codes("let z = 0; let x = 5 % z;") == V{"eval.division-by-zero"});
    CHECK(codes("let z = 0.0; let x = 5.0 / z;") == V{"eval.division-by-zero"});
    CHECK(codes("let a = [1]; let x = a[2];") == V{"eval.index-out-of-range"});
    CHECK(codes("let r = later(); let later_value = 1; fn later() -> int { return later_value; }") == V{"eval.uninitialized"});
  }
  SECTION("evaluation refuses a program that failed analysis") {
    auto p = parse("note C4 1/4;");  // a note outside a part
    const auto s = analyze(p.program);
    REQUIRE(s.has_errors());
    const auto e = evaluate(p.program, s);
    REQUIRE(e.diagnostics.size() == 1);
    CHECK(e.diagnostics[0].code == "eval.invalid-program");
    CHECK_FALSE(e.completed);
    CHECK(e.project.tracks.empty());
  }
}

TEST_CASE("eval: runaway programs are stopped (spec 10.7)", "[lang][eval]") {
  EvalOptions small;
  small.limits.max_steps = 10'000;

  SECTION("an endless loop") {
    const auto r = compile("while true { }", small);
    CHECK(codes("while true { }", small) == V{"eval.step-limit"});
    CHECK_FALSE(r.completed);
  }
  SECTION("a huge range") {
    CHECK(codes("for i in 0..1000000000 { }", small) == V{"eval.step-limit"});
  }
  SECTION("unbounded recursion") {
    EvalOptions o;
    o.limits.max_call_depth = 20;
    CHECK(codes("fn f() { f(); } f();", o) == V{"eval.call-depth"});
    CHECK(codes("fn f(n: int) -> int { return f(n + 1); } let x = f(0);", o) == V{"eval.call-depth"});
  }
  SECTION("too many events") {
    EvalOptions o;
    o.limits.max_events = 100;
    CHECK(codes(in_part("for i in 0..1000 { note 60 1/64; }"), o) == V{"eval.event-limit"});
    const auto r = compile(in_part("for i in 0..1000 { note 60 1/64; }"), o);
    CHECK(first_part(r).notes.size() == 100);  // what was built before the stop is kept
  }
  SECTION("a limit stops everything, unlike an ordinary error") {
    const auto r = compile("track a { part p { while true { } } } track b { part q { note 60 1/4; } }", small);
    CHECK_FALSE(r.completed);
    CHECK(r.project.tracks.size() == 1);
  }
  SECTION("normal programs fit comfortably") {
    CHECK(codes(in_part("for i in 0..1000 { note 60 + i % 12 1/16; }")).empty());
  }
  SECTION("cancellation") {
    std::stop_source src;
    src.request_stop();
    EvalOptions o;
    o.stop = src.get_token();
    const auto r = compile("while true { }", o);
    CHECK_FALSE(r.completed);
    REQUIRE(r.diagnostics.size() == 1);
    CHECK(r.diagnostics[0].code == "eval.cancelled");
    CHECK(r.diagnostics[0].severity == Severity::Note);
    CHECK_FALSE(r.has_errors());
  }
}

TEST_CASE("compile: the whole pipeline", "[lang][eval]") {
  SECTION("syntax errors stop before evaluation") {
    const auto r = compile("track t { part p { note C4 1/4 } }");
    CHECK(r.has_errors());
    CHECK_FALSE(r.evaluated);
    CHECK(r.project.tracks.empty());
    CHECK(r.diagnostics[0].code == "parse.expected-token");
  }
  SECTION("semantic errors stop before evaluation, with diagnostics merged in order") {
    const auto r = compile("let x: int = \"a\"; note C4 1/4;");
    CHECK_FALSE(r.evaluated);
    REQUIRE(r.diagnostics.size() == 2);
    CHECK(r.diagnostics[0].code == "sema.type-mismatch");
    CHECK(r.diagnostics[1].code == "sema.misplaced-event");
  }
  SECTION("warnings do not block evaluation") {
    const auto r = compile("1 + 2; track t { part p { note C4 1/4; } }");
    CHECK(r.evaluated);
    CHECK_FALSE(r.has_errors());
    REQUIRE(r.diagnostics.size() == 1);
    CHECK(r.diagnostics[0].severity == Severity::Warning);
    CHECK(r.project.tracks.size() == 1);
  }
  SECTION("evaluation is deterministic") {
    const std::string src = "pattern p() { for i in 0..3 { note 60 + i 1/4; } } track t { part q { p(); p(); } }";
    const auto a = ok(src);
    const auto b = ok(src);
    REQUIRE(first_part(a).notes.size() == first_part(b).notes.size());
    for (std::size_t i = 0; i < first_part(a).notes.size(); ++i) {
      CHECK(first_part(a).notes[i].identity == first_part(b).notes[i].identity);
      CHECK(first_part(a).notes[i].start == first_part(b).notes[i].start);
    }
  }
}

TEST_CASE("eval: arbitrary programs never crash or hang", "[lang][eval]") {
  std::uint64_t state = 0xFEEDFACE12345678ULL;
  auto next = [&] {
    state = state * 6364136223846793005ULL + 1442695040888963407ULL;
    return static_cast<std::uint32_t>(state >> 33);
  };
  const std::vector<std::string> pieces = {
      "let x = 1; ", "let y = x + 2; ", "x = x + 1; ", "tempo 90; ", "meter 3/4; ", "track t { ", "part p { ", "} ", "} ",
      "note C4 1/4; ", "note 60 + x 1/8; ", "rest 1/4; ", "rest 1/3; ", "for i in 0..3 { ", "for i in 0..100000 { ",
      "while x < 5 { x += 1; ", "while true { ", "if x > 1 { ", "} else { ", "fn f(a: int) -> int { return a; } ",
      "pattern q() { note C4 1/4; } ", "q(); ", "voice(\"v\"); ", "let l = [1, 2]; ", "l[0] = 5; ", "break; ", "continue; ",
      "@id(\"a\") ", "x = 1 / 0; ", "note x 1/4; ", "section s { ", "fn g() { g(); } g(); "};
  for (int round = 0; round < 1500; ++round) {
    std::string src;
    const auto n = next() % 24;
    for (std::uint32_t i = 0; i < n; ++i) src += pieces[next() % pieces.size()];
    INFO("round " << round << ": " << src);
    EvalOptions opt;
    opt.limits.max_steps = 5000;
    opt.limits.max_call_depth = 16;
    opt.limits.max_events = 500;
    const auto r = compile(src, opt);
    for (const auto& t : r.project.tracks) {
      for (const auto& p : t.parts) {
        for (const auto& note : p.notes) {
          CHECK(note.duration.value > 0);
          CHECK(note.midi_note >= 0);
          CHECK(note.midi_note <= 127);
        }
      }
    }
  }
}

TEST_CASE("eval: @vibrato is inherited, overridden and switched off", "[lang][eval][vibrato]") {
  const auto r = lvce::lang::compile(R"(
    pattern p() { note C4 1/4 "a"; }
    track t {
      @vibrato(50, 6) part a {
        note C4 1/4 "a";
        @vibrato(0) note C4 1/4 "a";
        @vibrato for i in 0..1 { p(); }
        note C4 1/4 "a";
      }
      part b { note C4 1/4 "a"; @vibrato(10 + 10, 5, 0) p(); note C4 1/4 "a"; }
    }
  )");
  REQUIRE_FALSE(r.has_errors());
  const auto& a = r.project.tracks[0].parts[0].notes;
  const auto& b = r.project.tracks[0].parts[1].notes;
  REQUIRE(a.size() == 4);
  REQUIRE(b.size() == 3);
  CHECK(a[0].vibrato == lvce::core::Vibrato{50, 6, 0.25});
  CHECK_FALSE(a[1].vibrato);
  CHECK(a[2].vibrato == lvce::core::Vibrato{});
  CHECK(a[3].vibrato == lvce::core::Vibrato{50, 6, 0.25});
  CHECK_FALSE(b[0].vibrato);
  CHECK(b[1].vibrato == lvce::core::Vibrato{20, 5, 0});
  CHECK_FALSE(b[2].vibrato);
}

TEST_CASE("eval: invalid @vibrato is rejected", "[lang][eval][vibrato]") {
  const auto bad = [](const char* head) {
    return lvce::lang::compile(std::string("track t { part p { ") + head + " note C4 1/4; } }").has_errors();
  };
  CHECK(bad("@vibrato(500)"));
  CHECK(bad("@vibrato(30, 0)"));
  CHECK(bad("@vibrato(\"x\")"));
  CHECK(bad("@vibrato(1, 2, 3, 4)"));
  CHECK(bad("@vibrato @vibrato"));
  CHECK_FALSE(bad("@vibrato"));
}

TEST_CASE("eval: expression annotations are inherited and validated", "[lang][eval][expression]") {
  const auto r = lvce::lang::compile(R"(
    track t { @volume(80) @flags("g-5") part p {
      note C4 1/4 "a";
      @volume(120) @velocity(150) note C4 1/4 "a";
      @flags("") note C4 1/4 "a";
    } part q { note C4 1/4 "a"; } }
  )");
  REQUIRE_FALSE(r.has_errors());
  const auto& n = r.project.tracks[0].parts[0].notes;
  CHECK(n[0].expression == lvce::core::Expression{80, std::nullopt, "g-5"});
  CHECK(n[1].expression == lvce::core::Expression{120, 150, "g-5"});
  CHECK(n[2].expression == lvce::core::Expression{80, std::nullopt, ""});
  CHECK(r.project.tracks[0].parts[1].notes[0].expression == lvce::core::Expression{});
  const auto bad = [](const char* head) {
    return lvce::lang::compile(std::string("track t { part p { ") + head + " note C4 1/4; } }").has_errors();
  };
  CHECK(bad("@volume(201)"));
  CHECK(bad("@velocity"));
  CHECK(bad("@velocity(\"x\")"));
  CHECK(bad("@flags(5)"));
  CHECK(bad("@flags(\"g 5\")"));
  CHECK(bad("@volume(1) @volume(2)"));
}

TEST_CASE("eval: pan is inherited like volume and limited to -100..100", "[lang][eval][expression]") {
  const auto r = lvce::lang::compile(R"(
    @pan(-60) track t { part p { note C4 1/4 "a"; @pan(25) note C4 1/4 "a"; } }
  )");
  REQUIRE_FALSE(r.has_errors());
  CHECK(r.project.tracks[0].parts[0].notes[0].expression.pan == -60.0);
  CHECK(r.project.tracks[0].parts[0].notes[1].expression.pan == 25.0);
  CHECK(lvce::lang::compile("track t { part p { @pan(101) note C4 1/4; } }").has_errors());
  CHECK(lvce::lang::compile("track t { part p { @pan(-101) note C4 1/4; } }").has_errors());
}
