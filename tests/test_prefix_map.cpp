#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <lvce/core/note_name.hpp>
#include <lvce/voicebank/loader.hpp>
#include <lvce/voicebank/prefix_map.hpp>

using namespace lvce::voicebank;
namespace fs = std::filesystem;

namespace {

struct TempDir {
  fs::path path;
  TempDir() {
    static int counter = 0;
    path = fs::temp_directory_path() / ("lvce_pm_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) +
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

// A bank whose oto.ini holds the given aliases (all pointing at one sample file).
void make_bank(const TempDir& d, std::initializer_list<const char*> aliases, const std::string& oto_prefix = {}) {
  std::string oto = oto_prefix;
  for (const char* a : aliases) oto += std::string("x.wav=") + a + ",0,0,0,0,0\n";
  write(d.path / "oto.ini", oto);
  write(d.path / "x.wav", "RIFF");
}

}  // namespace

TEST_CASE("note names: round trip and rejection", "[notename]") {
  using namespace lvce::core;
  CHECK(note_name(60) == "C4");
  CHECK(note_name(0) == "C-1");
  CHECK(note_name(127) == "G9");
  for (int m = 0; m <= 127; ++m) REQUIRE(parse_note_name(note_name(m)) == m);
  CHECK_FALSE(parse_note_name("Db4").has_value());
  CHECK_FALSE(parse_note_name("C4 ").has_value());
  CHECK_FALSE(parse_note_name("c4").has_value());
  CHECK_FALSE(parse_note_name("").has_value());
}

TEST_CASE("prefix.map: basic parsing and alias formation", "[prefixmap]") {
  const auto r = parse_prefix_map("C4\t\t_high\nD4\tpre_\t\nE4\tp\ts\n");
  CHECK(r.diagnostics.empty());
  REQUIRE(r.map.size() == 3);
  CHECK(r.map.apply(60, "a") == "a_high");
  CHECK(r.map.apply(62, "a") == "pre_a");
  CHECK(r.map.apply(64, "a") == "pas");
  CHECK(r.map.apply(61, "a") == "a");  // unmapped note: lyric unchanged
  CHECK(r.map.find(61) == nullptr);
}

TEST_CASE("prefix.map: CRLF, comments and blank lines", "[prefixmap]") {
  const auto r = parse_prefix_map("# comment\r\n\r\nC4\t\t_h\r\n; another\r\nD4\tp\t\r\n");
  CHECK(r.diagnostics.empty());
  REQUIRE(r.map.size() == 2);
  CHECK(r.map.find(60)->suffix == "_h");  // no stray '\r'
  CHECK(r.map.find(62)->prefix == "p");
}

TEST_CASE("prefix.map: prefix and suffix are kept exactly", "[prefixmap]") {
  const auto r = parse_prefix_map("C4\t \xEF\xBD\x98 \t _s \n");
  REQUIRE(r.map.size() == 1);
  CHECK(r.map.find(60)->prefix == " \xEF\xBD\x98 ");
  CHECK(r.map.find(60)->suffix == " _s ");
}

TEST_CASE("prefix.map: a lone note name means empty prefix and suffix", "[prefixmap]") {
  const auto r = parse_prefix_map("E4\n");
  CHECK(r.diagnostics.empty());
  REQUIRE(r.map.size() == 1);
  CHECK(r.map.apply(64, "a") == "a");
}

TEST_CASE("prefix.map: bad lines are reported with line numbers and skipped", "[prefixmap]") {
  const auto r = parse_prefix_map("C4\t\t_ok\nDb4\tx\t\nC4 _space_separated\nZ9\t\t\nF4\t\t_fine\n");
  REQUIRE(r.diagnostics.size() == 3);
  CHECK(r.diagnostics[0].line == 2);  // flats are not UTAU names
  CHECK(r.diagnostics[1].line == 3);  // space-separated, not tab-separated
  CHECK(r.diagnostics[2].line == 4);
  CHECK(r.map.size() == 2);
  CHECK(r.map.find(60) != nullptr);
  CHECK(r.map.find(65) != nullptr);
}

TEST_CASE("prefix.map: extra fields and duplicate notes warn", "[prefixmap]") {
  auto r = parse_prefix_map("C4\ta\tb\tc\n");
  REQUIRE(r.diagnostics.size() == 1);
  CHECK(r.diagnostics[0].message.find("extra") != std::string::npos);
  CHECK(r.map.find(60)->suffix == "b");

  r = parse_prefix_map("C4\t\t_one\nC4\t\t_two\n");
  REQUIRE(r.diagnostics.size() == 1);
  CHECK(r.diagnostics[0].line == 2);
  CHECK(r.map.find(60)->suffix == "_two");  // last wins
}

TEST_CASE("prefix.map: empty input", "[prefixmap]") {
  CHECK(parse_prefix_map("").map.empty());
  CHECK(parse_prefix_map("\n\n").diagnostics.empty());
}

TEST_CASE("loader: no prefix.map leaves resolution plain", "[prefixmap][loader]") {
  TempDir d;
  make_bank(d, {"a", "a_high"});
  const auto vb = load_voicebank(d.path);
  REQUIRE(vb.has_value());
  CHECK(vb->prefix_map.empty());
  const auto r = vb->resolve(60, "a");
  CHECK(r.alias == "a");
  CHECK_FALSE(r.mapped);
  CHECK_FALSE(r.fell_back);
  CHECK(r.refs->size() == 1);
}

TEST_CASE("loader: prefix.map selects the pitch-specific alias", "[prefixmap][loader]") {
  TempDir d;
  make_bank(d, {"a", "a_high"});
  write(d.path / "prefix.map", "C4\t\t_high\nE4\t\t_missing\n");
  const auto vb = load_voicebank(d.path);
  REQUIRE(vb.has_value());
  CHECK(vb->prefix_map.size() == 2);

  const auto mapped = vb->resolve(60, "a");
  CHECK(mapped.alias == "a_high");
  CHECK(mapped.mapped);
  CHECK_FALSE(mapped.fell_back);
  REQUIRE(mapped.refs->size() == 1);
  CHECK(vb->at(mapped.refs->front()).oto.alias == "a_high");

  const auto unmapped = vb->resolve(61, "a");  // no entry for C#4
  CHECK(unmapped.alias == "a");
  CHECK_FALSE(unmapped.mapped);
  CHECK_FALSE(unmapped.fell_back);

  const auto fallback = vb->resolve(64, "a");  // mapped alias "a_missing" does not exist
  CHECK(fallback.alias == "a");
  CHECK_FALSE(fallback.mapped);
  CHECK(fallback.fell_back);
  CHECK(fallback.refs->size() == 1);

  const auto none = vb->resolve(60, "zzz");  // nothing under either name
  CHECK(none.fell_back);
  CHECK(none.refs->empty());
}

TEST_CASE("loader: prefix.map in CP932 is decoded", "[prefixmap][loader]") {
  TempDir d;
  make_bank(d, {"\xE3\x81\x82" "a"});             // oto.ini alias "あa" in UTF-8
  write(d.path / "prefix.map", "C4\t\x82\xA0\t\r\n");  // prefix "あ" in CP932
  const auto vb = load_voicebank(d.path);
  REQUIRE(vb.has_value());
  REQUIRE(vb->prefix_map.size() == 1);
  CHECK(vb->prefix_map.find(60)->prefix == "\xE3\x81\x82");
  const auto r = vb->resolve(60, "a");
  CHECK(r.mapped);
  CHECK(r.alias == "\xE3\x81\x82" "a");
}

TEST_CASE("loader: prefix.map diagnostics carry the file name; matching is checked", "[prefixmap][loader]") {
  TempDir d;
  make_bank(d, {"a", "a_high"});
  write(d.path / "Prefix.Map", "C4\t\t_high\nD4\t\t_nope\nBAD LINE\n");  // name matched case-insensitively
  const auto vb = load_voicebank(d.path);
  REQUIRE(vb.has_value());
  CHECK(vb->prefix_map.size() == 2);

  bool bad_line = false, no_match = false, c4_flagged = false;
  for (const auto& dg : vb->diagnostics) {
    if (dg.file != "Prefix.Map") continue;
    if (dg.line == 3) bad_line = true;
    if (dg.message.find("for D4") != std::string::npos) no_match = true;
    if (dg.message.find("for C4") != std::string::npos) c4_flagged = true;
  }
  CHECK(bad_line);
  CHECK(no_match);          // "_nope" matches no alias
  CHECK_FALSE(c4_flagged);  // "_high" does
}

TEST_CASE("loader: an undecodable prefix.map is an error diagnostic, not a crash", "[prefixmap][loader]") {
  TempDir d;
  make_bank(d, {"a"});
  write(d.path / "prefix.map", "C4\t\x81\t\n");  // truncated CP932 lead byte
  LoadOptions opt;
  opt.encoding = TextEncoding::Utf8;
  const auto vb = load_voicebank(d.path, opt);
  REQUIRE(vb.has_value());
  CHECK(vb->prefix_map.empty());
  bool error = false;
  for (const auto& dg : vb->diagnostics) {
    error = error || (dg.severity == Diagnostic::Severity::Error && dg.file == "prefix.map");
  }
  CHECK(error);
}
