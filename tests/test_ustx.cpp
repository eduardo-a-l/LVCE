#include <string>

#include <catch2/catch_test_macros.hpp>

#include <lvce/app/ustx.hpp>
#include <lvce/lang/compile.hpp>

namespace {
lvce::app::Ustx convert(const std::string& source) {
  const auto song = lvce::lang::compile(source);
  REQUIRE_FALSE(song.has_errors());
  return lvce::app::to_ustx(song.project, {.name = "s", .singer = "TETO"});
}
bool has(const lvce::app::Ustx& u, const std::string& s) { return u.text.find(s) != std::string::npos; }
std::size_t count(const lvce::app::Ustx& u, const std::string& s) {
  std::size_t n = 0;
  for (auto at = u.text.find(s); at != std::string::npos; at = u.text.find(s, at + 1)) ++n;
  return n;
}
}  // namespace

TEST_CASE("ustx: tracks, notes and expressions", "[app][ustx]") {
  const auto u = convert(R"(
    tempo 100;
    @pan(-30) track lead { part v { @velocity(120) @volume(80) @flags("g-5B10") note C4 1/4 "ka"; note E4 1/4 "a"; } }
    track other { voice("Second"); part v { note G4 1/2 "a か"; } }
  )");
  CHECK(u.warnings.empty());
  CHECK(has(u, "ustx_version: \"0.6\""));
  CHECK(has(u, "bpm: 100"));
  CHECK(has(u, "singer: \"TETO\""));
  CHECK(has(u, "singer: \"Second\""));
  CHECK(has(u, "pan: -30"));
  CHECK(has(u, "lyric: \"か\""));    // romaji becomes kana
  CHECK(has(u, "lyric: \"a か\""));  // an alias stays
  CHECK(has(u, "abbr: vel, value: 120"));
  CHECK(has(u, "abbr: vol, value: 80"));
  CHECK(has(u, "abbr: gen, value: -5"));
  CHECK(has(u, "abbr: bre, value: 10"));
  CHECK(has(u, "tone: 64"));
  CHECK(has(u, "y: -40, shape: io"));  // the glide from C4 up to E4
}

TEST_CASE("ustx: morae become notes", "[app][ustx]") {
  const auto u = convert("track t { part p { note C4 1/2 \"gakkou\"; note C4 1/4 \"ー\"; note C4 1/4 \"\"; } }");
  CHECK(count(u, "  - position:") == 4);  // が こ う お (the っ is a gap)
  CHECK(has(u, "position: 480\n    duration: 240"));
  CHECK(has(u, "lyric: \"お\"") == false);  // ー repeats the vowel of the mora before it
  CHECK(count(u, "lyric: \"う\"") == 2);
}

TEST_CASE("ustx: vibrato and what cannot be carried over", "[app][ustx]") {
  const auto u = convert("track t { part p { @vibrato(2, 5, 0.2) note C4 1/2 \"a\"; @pan(50) @flags(\"Mt3\") note C4 1/4 \"a\"; } }");
  CHECK(has(u, "vibrato: {length: 80.0, period: 200.0, depth: 5.0"));
  CHECK(u.warnings.size() == 3);
}
