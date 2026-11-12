#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>

#include <lvce/voicebank/character.hpp>
#include <lvce/voicebank/loader.hpp>
#include <lvce/voicebank/oto.hpp>
#include <lvce/voicebank/text.hpp>

using namespace lvce::voicebank;
namespace fs = std::filesystem;

namespace {

struct TempDir {
  fs::path path;
  TempDir() {
    path = fs::temp_directory_path() /
           ("lvce_test_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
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

}  // namespace

TEST_CASE("CP932 decoding", "[voicebank][text]") {
  REQUIRE(decode_to_utf8("\x82\xa0", TextEncoding::Cp932).value() == "あ");
  REQUIRE(decode_to_utf8("\x8f\x64\x89\xb9", TextEncoding::Cp932).value() == "重音");
  REQUIRE(decode_to_utf8("plain", TextEncoding::Cp932).value() == "plain");
  REQUIRE_FALSE(decode_to_utf8("\x82", TextEncoding::Cp932).has_value());  // truncated pair
}

TEST_CASE("UTF-8 decoding is strict", "[voicebank][text]") {
  REQUIRE(decode_to_utf8("\xef\xbb\xbf" "abc", TextEncoding::Utf8).value() == "abc");  // BOM removed
  REQUIRE(decode_to_utf8("あ", TextEncoding::Utf8).value() == "あ");
  REQUIRE_FALSE(decode_to_utf8("\xc0\x80", TextEncoding::Utf8).has_value());      // overlong
  REQUIRE_FALSE(decode_to_utf8("\xed\xa0\x80", TextEncoding::Utf8).has_value());   // surrogate
  REQUIRE_FALSE(decode_to_utf8("\x82\xa0", TextEncoding::Utf8).has_value());       // CP932 bytes
}

TEST_CASE("Encoding detection", "[voicebank][text]") {
  REQUIRE(detect_text_encoding("ascii only") == TextEncoding::Utf8);
  REQUIRE(detect_text_encoding("あ") == TextEncoding::Utf8);
  REQUIRE(detect_text_encoding("\xef\xbb\xbf" "x") == TextEncoding::Utf8);
  REQUIRE(detect_text_encoding("\x82\xa0") == TextEncoding::Cp932);
}

TEST_CASE("Path separators are normalized", "[voicebank][text]") {
  REQUIRE(normalize_path_separators("dir\\sub\\_a.wav") == "dir/sub/_a.wav");
}

TEST_CASE("oto.ini parsing", "[voicebank][oto]") {
  const auto r = parse_oto(
      "_a.wav=a,24,56,73,5,20\r\n"
      "_a.wav=- a,24.5,56,-73,5,20\r\n"
      "\r\n"
      "b.wav=,1,2,3,4,5\r\n");
  REQUIRE(r.diagnostics.empty());
  REQUIRE(r.entries.size() == 3);
  CHECK(r.entries[0].wav_file == "_a.wav");
  CHECK(r.entries[0].alias == "a");
  CHECK(r.entries[0].offset == Catch::Approx(24));
  CHECK(r.entries[0].preutterance == Catch::Approx(5));
  CHECK(r.entries[0].overlap == Catch::Approx(20));
  CHECK(r.entries[1].alias == "- a");
  CHECK(r.entries[1].offset == Catch::Approx(24.5));
  CHECK(r.entries[1].cutoff == Catch::Approx(-73));  // kept as written
  CHECK(r.entries[2].alias == "b");                  // empty alias -> file stem
  CHECK(r.entries[2].line == 4);
}

TEST_CASE("oto.ini malformed lines produce diagnostics", "[voicebank][oto]") {
  const auto r = parse_oto(
      "no equals sign\n"
      "x.wav=a,1,2,zzz,4,5\n"
      "y.wav=a,1,2\n"
      "z.wav=a,1,2,3,4,5,6\n"
      "=a,1,2,3,4,5\n");
  REQUIRE(r.entries.size() == 2);  // y.wav (padded) and z.wav (extra ignored)
  CHECK(r.entries[0].wav_file == "y.wav");
  CHECK(r.entries[0].cutoff == 0.0);
  std::size_t errors = 0, warnings = 0;
  for (const auto& d : r.diagnostics) (d.severity == Diagnostic::Severity::Error ? errors : warnings)++;
  CHECK(errors == 3);
  CHECK(warnings == 2);
}

TEST_CASE("character.txt parsing", "[voicebank][character]") {
  const auto c = parse_character(
      "name=Teto\r\nimage=teto.bmp\r\nsample=dir\\_a.wav\r\nfree text line\r\nweb:https://example.org/\r\n");
  CHECK(c.name == "Teto");
  CHECK(c.image == "teto.bmp");
  CHECK(c.sample == "dir\\_a.wav");
  CHECK(normalize_path_separators(c.sample) == "dir/_a.wav");
  CHECK(c.fields.size() == 3);
  CHECK(c.extra_lines.size() == 2);
}

TEST_CASE("Loader: CP932 bank in a Unicode-named sub-bank directory", "[voicebank][loader]") {
  TempDir tmp;
  const fs::path sub = tmp.path / fs::path(u8"重音");
  write(sub / "oto.ini",
        "_\x82\xa0.wav=\x82\xa0,24,56,73,5,20\r\n"
        "_\x82\xa0.wav=- \x82\xa0,24,56,73,5,20\r\n"
        "A.WAV=up,0,0,0,0,0\r\n"
        "ghost.wav=ghost,0,0,0,0,0\r\n");
  write(sub / fs::path(u8"_あ.wav"), "RIFF");
  write(sub / "a.wav", "RIFF");  // referenced as A.WAV: case differs
  write(tmp.path / "character.txt", "name=\x8f\x64\x89\xb9\r\nsample=\x8f\x64\x89\xb9\\_\x82\xa0.wav\r\n");

  auto vb = load_voicebank(tmp.path);
  REQUIRE(vb.has_value());
  REQUIRE(vb->oto_files.size() == 1);
  CHECK(vb->oto_files[0].encoding == TextEncoding::Cp932);
  CHECK(vb->entry_count() == 4);
  CHECK(vb->character.name == "重音");

  const auto& hits = vb->lookup("あ");
  REQUIRE(hits.size() == 1);
  const auto& e = vb->at(hits[0]);
  CHECK(e.oto.offset == Catch::Approx(24));
  CHECK(e.sample_exists);
  CHECK(vb->lookup("- あ").size() == 1);
  CHECK(vb->lookup("nonexistent").empty());

  // Case-insensitive fallback resolves A.WAV -> a.wav; the genuinely missing sample is an error.
  CHECK(vb->at(vb->lookup("up")[0]).sample_exists);
  CHECK_FALSE(vb->at(vb->lookup("ghost")[0]).sample_exists);
  bool saw_missing = false;
  for (const auto& d : vb->diagnostics) {
    if (d.severity == Diagnostic::Severity::Error && d.message.find("ghost.wav") != std::string::npos) saw_missing = true;
  }
  CHECK(saw_missing);
}

TEST_CASE("Loader: full-width and half-width aliases stay distinct", "[voicebank][loader]") {
  TempDir tmp;
  write(tmp.path / "oto.ini",
        "x.wav=x,0,0,0,0,0\n"
        "x.wav=\xef\xbd\x98,0,0,0,0,0\n");  // U+FF58 FULLWIDTH LATIN SMALL LETTER X (UTF-8)
  write(tmp.path / "x.wav", "RIFF");
  auto vb = load_voicebank(tmp.path);
  REQUIRE(vb.has_value());
  CHECK(vb->lookup("x").size() == 1);
  CHECK(vb->lookup("\xef\xbd\x98").size() == 1);
}

TEST_CASE("Loader: invalid root and empty bank", "[voicebank][loader]") {
  CHECK_FALSE(load_voicebank("/definitely/not/here").has_value());
  TempDir tmp;
  auto vb = load_voicebank(tmp.path);
  REQUIRE(vb.has_value());
  CHECK(vb->entry_count() == 0);
  CHECK_FALSE(vb->diagnostics.empty());
}

TEST_CASE("Loader: forced wrong encoding is reported, not hidden", "[voicebank][loader]") {
  TempDir tmp;
  write(tmp.path / "oto.ini", "_\x82\xa0.wav=\x82\xa0,0,0,0,0,0\r\n");
  LoadOptions opt;
  opt.encoding = TextEncoding::Utf8;
  auto vb = load_voicebank(tmp.path, opt);
  REQUIRE(vb.has_value());
  CHECK(vb->entry_count() == 0);
  REQUIRE_FALSE(vb->diagnostics.empty());
  CHECK(vb->diagnostics[0].severity == Diagnostic::Severity::Error);
}

// Optional integration test against a real, locally installed voicebank. The bank is never part of
// the repository (its license forbids redistribution). Set LVCE_TEST_VOICEBANK_TETO to the folder
// that contains character.txt, e.g. the extracted "TETO-tandoku-100619" library.
TEST_CASE("Real voicebank: Kasane Teto standalone library", "[voicebank][integration]") {
  const char* env = std::getenv("LVCE_TEST_VOICEBANK_TETO");
  if (env == nullptr) SKIP("LVCE_TEST_VOICEBANK_TETO is not set");
  auto vb = load_voicebank(fs::path(std::u8string(reinterpret_cast<const char8_t*>(env))));
  REQUIRE(vb.has_value());
  CHECK(vb->oto_files.size() == 2);
  CHECK(vb->entry_count() == 358);  // 319 + 39
  for (const auto& f : vb->oto_files) CHECK(f.encoding == TextEncoding::Cp932);
  CHECK(vb->character.name == "重音テト（かさねてと）音声ライブラリー");
  CHECK(normalize_path_separators(vb->character.sample) == "重音テト単独音/_にゃ.wav");

  const auto& a = vb->lookup("あ");
  REQUIRE_FALSE(a.empty());
  const auto& e = vb->at(a[0]).oto;
  CHECK(e.wav_file == "_あ.wav");
  CHECK(e.offset == Catch::Approx(24));
  CHECK(e.consonant == Catch::Approx(56));
  CHECK(e.cutoff == Catch::Approx(73));
  CHECK(e.preutterance == Catch::Approx(5));
  CHECK(e.overlap == Catch::Approx(20));
  CHECK(vb->lookup("- あ").size() == 1);
  CHECK(vb->lookup("* あ").size() == 1);

  // Every referenced sample exists, and nothing was reported as an error.
  for (const auto& f : vb->oto_files)
    for (const auto& r : f.entries) CHECK(r.sample_exists);
  for (const auto& d : vb->diagnostics) CHECK(d.severity != Diagnostic::Severity::Error);

  // Full-width 'ｘか' (extra bank) is a different alias from half-width 'xか'.
  CHECK(vb->lookup("ｘか").size() == 1);
  CHECK(vb->lookup("xか").size() == 1);
}
