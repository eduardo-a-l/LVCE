#include <catch2/catch_test_macros.hpp>
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <lvce/voicebank/zip.hpp>

#include "helpers/deflate_fixtures.hpp"
#include "helpers/zip_builder.hpp"

using namespace lvce::voicebank;
using lvce::testing::ZipSpec;
using lvce::testing::build_zip;
using lvce::testing::unicode_path_extra;

namespace {

ZipSpec file(std::string name, std::string data) {
  ZipSpec s;
  s.raw_name = std::move(name);
  s.data = std::move(data);
  return s;
}

ZipArchive open_ok(const std::string& bytes, const ZipOpenOptions& o = {}) {
  auto r = ZipArchive::open_memory(bytes, o);
  REQUIRE(r.has_value());
  return std::move(*r);
}

std::string open_err(const std::string& bytes) {
  auto r = ZipArchive::open_memory(bytes);
  REQUIRE_FALSE(r.has_value());
  return r.error();
}

bool has(const std::string& s, const char* part) { return s.find(part) != std::string::npos; }

// "あ" / "ソ" etc. as CP932 and UTF-8.
const std::string kAKana932 = "\x82\xA0";
const std::string kAKanaUtf8 = "\xE3\x81\x82";

}  // namespace

TEST_CASE("zip: stored and deflated entries read back and verify", "[zip]") {
  std::vector<ZipSpec> specs;
  specs.push_back(file("plain.txt", "hello zip"));
  for (const auto& f : lvce::testing::deflate_fixtures()) {
    if (std::string(f.name) != "repeat") continue;
    ZipSpec s;
    s.raw_name = "packed.bin";
    for (int i = 0; i < 100; ++i) s.data += "abcabcabc";
    s.method = 8;
    s.packed = f.packed;
    specs.push_back(s);
  }
  const auto ar = open_ok(build_zip(specs));
  REQUIRE(ar.entries().size() == 2);
  CHECK(ar.entries()[0].method == 0);
  CHECK(ar.entries()[1].method == 8);
  CHECK(*ar.read(0) == "hello zip");
  CHECK(ar.read(1)->size() == 900);
  CHECK(ar.warnings().empty());
}

TEST_CASE("zip: an archive with a trailing comment and an empty archive", "[zip]") {
  const auto ar = open_ok(build_zip({file("a.txt", "x")}, "a comment"));
  CHECK(ar.entries().size() == 1);
  const auto empty = open_ok(build_zip({}));
  CHECK(empty.entries().empty());
}

TEST_CASE("zip: not-a-zip inputs are rejected", "[zip]") {
  CHECK(has(open_err(""), "too small"));
  CHECK(has(open_err(std::string(100, 'x')), "not a ZIP"));
  auto z = build_zip({file("a", "b")});
  CHECK(has(open_err(z.substr(0, z.size() - 5)), "not a ZIP"));  // truncated: EOCD cut
}

TEST_CASE("zip: unsupported features give clear errors", "[zip]") {
  auto z = build_zip({file("a", "b")});
  // Flip the entry count to the ZIP64 sentinel.
  auto zip64 = z;
  zip64[zip64.size() - 22 + 10] = '\xFF';
  zip64[zip64.size() - 22 + 11] = '\xFF';
  zip64[zip64.size() - 22 + 8] = '\xFF';
  zip64[zip64.size() - 22 + 9] = '\xFF';
  CHECK(has(open_err(zip64), "ZIP64"));
  // Multi-disk marker.
  auto multi = z;
  multi[multi.size() - 22 + 4] = '\x01';
  CHECK(has(open_err(multi), "multi-disk"));
}

TEST_CASE("zip: encrypted and unknown-method entries cannot be read", "[zip]") {
  ZipSpec enc = file("secret.bin", "data");
  enc.flags = 1;
  ZipSpec weird = file("weird.bin", "data");
  weird.method = 14;  // LZMA
  const auto ar = open_ok(build_zip({enc, weird}));
  CHECK(has(ar.read(0).error(), "encrypted"));
  CHECK(has(ar.read(1).error(), "unsupported compression method 14"));
  const auto pv = make_preview(ar);
  CHECK(pv.warnings.size() >= 2);
}

TEST_CASE("zip: reads are bounded and verified", "[zip]") {
  const auto ar = open_ok(build_zip({file("a.txt", "0123456789")}));
  CHECK(ar.read(0, 10).has_value());
  CHECK(has(ar.read(0, 9).error(), "larger than the allowed size"));
  CHECK(has(ar.read(7).error(), "no such entry"));

  const auto bad_crc = open_ok([&] {
    ZipSpec s = file("a.txt", "0123456789");
    s.crc_override = 0x12345678;
    return build_zip({s});
  }());
  CHECK(has(bad_crc.read(0).error(), "CRC-32"));
}

TEST_CASE("zip: a lying declared size cannot inflate past its limit", "[zip]") {
  ZipSpec s;
  s.raw_name = "bomb.bin";
  for (const auto& f : lvce::testing::deflate_fixtures()) {
    if (std::string(f.name) == "repeat") {
      for (int i = 0; i < 100; ++i) s.data += "abcabcabc";
      s.packed = f.packed;
    }
  }
  s.method = 8;
  s.declared_size_override = 10;  // claims 10 bytes, stream actually produces 900
  const auto ar = open_ok(build_zip({s}));
  const auto r = ar.read(0);
  REQUIRE_FALSE(r.has_value());
  CHECK(has(r.error(), "exceeds"));
}

TEST_CASE("zip: local header must agree with the central directory", "[zip]") {
  ZipSpec s = file("good.txt", "data");
  s.local_name_override = "evil.txt";
  const auto ar = open_ok(build_zip({s}));
  CHECK(has(ar.read(0).error(), "does not match"));
}

TEST_CASE("zip: overlapping entries are rejected", "[zip]") {
  auto z = build_zip({file("a.txt", std::string(200, 'a')), file("b.txt", "b")});
  // Point the second central-directory entry at the first entry's offset (0).
  const std::size_t cd_start = z.size() - 22 - (46 + 5) * 2;
  const std::size_t second = cd_start + 46 + 5;
  z[second + 42] = 0;
  z[second + 43] = 0;
  z[second + 44] = 0;
  z[second + 45] = 0;
  CHECK(has(open_err(z), "overlap"));
}

TEST_CASE("zip names: ASCII, UTF-8 flag, and Unicode extra field", "[zip][names]") {
  ZipSpec ascii = file("plain.txt", "a");
  ZipSpec flagged = file(kAKanaUtf8 + ".wav", "b");
  flagged.flags = 0x800;
  ZipSpec extra = file(kAKana932 + ".wav", "c");  // CP932 header name, Unicode path says UTF-8
  extra.extra = unicode_path_extra(extra.raw_name, kAKanaUtf8 + ".wav");
  const auto ar = open_ok(build_zip({ascii, flagged, extra}));
  REQUIRE(ar.entries().size() == 3);
  CHECK(ar.entries()[0].name_source == NameSource::Ascii);
  CHECK(ar.entries()[1].name_source == NameSource::Utf8Flag);
  CHECK(ar.entries()[1].name == kAKanaUtf8 + ".wav");
  CHECK(ar.entries()[2].name_source == NameSource::UnicodeExtraField);
  CHECK(ar.entries()[2].name == kAKanaUtf8 + ".wav");
  CHECK(ar.entries()[2].raw_name == kAKana932 + ".wav");  // raw bytes are preserved
}

TEST_CASE("zip names: a Unicode extra field for a different name is ignored", "[zip][names]") {
  ZipSpec s = file(kAKana932 + ".wav", "c");
  s.extra = unicode_path_extra(s.raw_name, "other.wav", 0xDEADBEEF);  // CRC does not match the header name
  const auto ar = open_ok(build_zip({s}));
  CHECK(ar.entries()[0].name_source == NameSource::DetectedCp932);
  CHECK(ar.entries()[0].name == kAKanaUtf8 + ".wav");
  REQUIRE(ar.warnings().size() == 1);
  CHECK(has(ar.warnings()[0], "malformed Unicode path"));
}

TEST_CASE("zip names: legacy CP932 is detected, UTF-8 without a flag is detected", "[zip][names]") {
  const auto cp = open_ok(build_zip({file(kAKana932 + ".wav", "x")}));
  CHECK(cp.entries()[0].name_source == NameSource::DetectedCp932);
  CHECK(cp.entries()[0].name == kAKanaUtf8 + ".wav");
  CHECK(cp.legacy_encoding() == NameEncoding::Cp932);

  const auto u8 = open_ok(build_zip({file(kAKanaUtf8 + ".wav", "x")}));  // some tools omit the flag
  CHECK(u8.entries()[0].name_source == NameSource::DetectedUtf8);
  CHECK(u8.entries()[0].name == kAKanaUtf8 + ".wav");
  CHECK(u8.legacy_encoding() == NameEncoding::Utf8);
}

TEST_CASE("zip names: the encoding can be forced", "[zip][names]") {
  // "\xC3\xA9" is "e-acute" in UTF-8 but also two valid half-width katakana in CP932, so the
  // bytes alone cannot say which was meant: Auto picks UTF-8 and reports the ambiguity.
  const std::string raw = "\xC3\xA9.wav";
  const auto auto_ar = open_ok(build_zip({file(raw, "x")}));
  CHECK(auto_ar.entries()[0].name_source == NameSource::DetectedUtf8);
  CHECK(auto_ar.entries()[0].name == "\xC3\xA9.wav");
  CHECK(auto_ar.names_ambiguous());
  const auto pv = make_preview(auto_ar);
  bool warned = false;
  for (const auto& w : pv.warnings) warned = warned || has(w, "UTF-8 or CP932");
  CHECK(warned);

  ZipOpenOptions o;
  o.names = NameEncoding::Cp932;
  const auto forced = open_ok(build_zip({file(raw, "x")}), o);
  CHECK(forced.entries()[0].name_source == NameSource::ForcedCp932);
  CHECK(forced.entries()[0].name == "\xEF\xBE\x83\xEF\xBD\xA9.wav");  // half-width katakana
  const auto c = name_candidates(raw);
  CHECK(c.utf8.has_value());
  CHECK(c.cp932.has_value());
}

TEST_CASE("zip names: bytes that only one encoding accepts are not ambiguous", "[zip][names]") {
  // UTF-8 "a-kana" is not a valid CP932 character, and CP932 "a-kana" is not valid UTF-8.
  CHECK_FALSE(open_ok(build_zip({file(kAKanaUtf8 + ".wav", "x")})).names_ambiguous());
  CHECK_FALSE(open_ok(build_zip({file(kAKana932 + ".wav", "x")})).names_ambiguous());
}

TEST_CASE("zip names: undecodable names are marked and escaped, never guessed", "[zip][names]") {
  ZipOpenOptions o;
  o.names = NameEncoding::Utf8;
  const auto ar = open_ok(build_zip({file(std::string("bad\x82\xA0.wav"), "x")}), o);
  const auto& e = ar.entries()[0];
  CHECK(e.name_source == NameSource::Undecodable);
  CHECK_FALSE(e.name_ok);
  CHECK(e.name == "bad%82%A0.wav");
  const auto pv = make_preview(ar);
  REQUIRE(pv.unsafe_entries.size() == 1);
  CHECK(has(pv.unsafe_entries[0].reason, "cannot be decoded"));
}

TEST_CASE("zip names: a CP932 trail byte 0x5C is not a path separator", "[zip][names]") {
  // "ソ" is 0x83 0x5C in CP932; converting backslashes before decoding would split the name.
  const auto ar = open_ok(build_zip({file(std::string("\x83\x5C.wav"), "x")}));
  CHECK(ar.entries()[0].name == "\xE3\x82\xBD.wav");
  CHECK_FALSE(ar.entries()[0].had_backslashes);
}

TEST_CASE("zip names: real backslash separators are converted and reported", "[zip][names]") {
  const auto ar = open_ok(build_zip({file("Voice\\sub\\a.wav", "x")}));
  CHECK(ar.entries()[0].name == "Voice/sub/a.wav");
  CHECK(ar.entries()[0].had_backslashes);
  const auto pv = make_preview(ar);
  bool warned = false;
  for (const auto& w : pv.warnings) warned = warned || has(w, "backslash");
  CHECK(warned);
}

TEST_CASE("zip names: name_candidates shows both decodings", "[zip][names]") {
  const auto c = name_candidates(kAKana932);
  CHECK(c.cp932 == kAKanaUtf8);
  CHECK_FALSE(c.utf8.has_value());
  const auto d = name_candidates(kAKanaUtf8);
  CHECK(d.utf8 == kAKanaUtf8);
}

TEST_CASE("path safety", "[zip][safety]") {
  for (const char* ok : {"a.wav", "Voice/a.wav", "Voice/sub/\xE3\x81\x82.wav", "dir/", "./a.wav", "a//b.wav",
                         "console.txt", "con_text.wav"}) {
    INFO(ok);
    CHECK_FALSE(unsafe_path_reason(ok).has_value());
  }
  struct Bad { const char* name; const char* reason; };
  for (const Bad& b : {Bad{"", "empty"}, Bad{"/etc/passwd", "absolute"}, Bad{"../evil", "parent"},
                       Bad{"a/../../evil", "parent"}, Bad{"C:/windows/x", "drive"}, Bad{"a/b:stream", "drive"},
                       Bad{"a/b\x01" "c", "control"}, Bad{"trail.", "trailing"}, Bad{"trail /x", "trailing"},
                       Bad{"CON", "reserved"}, Bad{"dir/nul.txt", "reserved"}, Bad{"Com1.wav", "reserved"},
                       Bad{"a/b?.wav", "Windows"}}) {
    INFO(b.name);
    const auto r = unsafe_path_reason(b.name);
    REQUIRE(r.has_value());
    CHECK(has(*r, b.reason));
  }
  CHECK(has(*unsafe_path_reason(std::string(300, 'a')), "too long"));
}

TEST_CASE("zip preview: classifies a typical voicebank", "[zip][preview]") {
  const auto ar = open_ok(build_zip({file("Bank/", ""), file("Bank/character.txt", "name=X"), file("Bank/prefix.map", "C4\t\t_h"),
                                     file("Bank/oto.ini", "a.wav=a,0,0,0,0,0"), file("Bank/a.wav", "RIFF"),
                                     file("Bank/a_wav.frq", "frq"), file("Bank/Sub/oto.ini", "b.wav=b,0,0,0,0,0"),
                                     file("Bank/Sub/b.wav", "RIFF")}));
  const auto pv = make_preview(ar);
  CHECK(pv.looks_like_voicebank);
  CHECK(pv.directory_count == 1);
  CHECK(pv.file_count == 7);
  CHECK(pv.oto_ini_paths == std::vector<std::string>{"Bank/oto.ini", "Bank/Sub/oto.ini"});
  CHECK(pv.character_txt == "Bank/character.txt");
  CHECK(pv.prefix_map == "Bank/prefix.map");
  CHECK(pv.wav_count == 2);
  CHECK(pv.frq_count == 1);
  CHECK(pv.common_root == "Bank");
  CHECK(pv.unsafe_entries.empty());
  CHECK(pv.warnings.empty());
}

TEST_CASE("zip preview: no common root when entries sit at the top level", "[zip][preview]") {
  const auto ar = open_ok(build_zip({file("oto.ini", "a.wav=a,0,0,0,0,0"), file("a.wav", "RIFF")}));
  const auto pv = make_preview(ar);
  CHECK(pv.common_root.empty());
  const auto two = make_preview(open_ok(build_zip({file("A/oto.ini", "x"), file("B/oto.ini", "y")})));
  CHECK(two.common_root.empty());
}

TEST_CASE("zip preview: flags unsafe entries, symlinks and duplicates", "[zip][preview]") {
  ZipSpec link = file("link", "target");
  link.made_by = static_cast<std::uint16_t>(3 << 8);
  link.ext_attr = 0120777U << 16;
  const auto ar = open_ok(build_zip({file("../evil.wav", "x"), file("C:/x.wav", "x"), link, file("ok.wav", "x"),
                                     file("ok.wav", "y"), file("OK.WAV", "z")}));
  const auto pv = make_preview(ar);
  CHECK(pv.unsafe_entries.size() == 3);
  CHECK_FALSE(pv.looks_like_voicebank);
  bool dup = false, folded = false, no_oto = false;
  for (const auto& w : pv.warnings) {
    dup = dup || has(w, "duplicate entry");
    folded = folded || has(w, "only by letter case");
    no_oto = no_oto || has(w, "no oto.ini");
  }
  CHECK(dup);
  CHECK(folded);
  CHECK(no_oto);
  bool symlink = false;
  for (const auto& u : pv.unsafe_entries) symlink = symlink || has(u.reason, "symbolic");
  CHECK(symlink);
}

TEST_CASE("zip preview: sizes saturate instead of overflowing", "[zip][preview]") {
  ZipSpec big = file("a.bin", "x");
  big.declared_size_override = 0xFFFFFFFEu;
  const auto ar = open_ok(build_zip({big, big}));
  CHECK(make_preview(ar).total_size == 2ULL * 0xFFFFFFFEu);
}

// Optional integration test against a real, locally held archive. The archive is never part of
// the repository: set LVCE_TEST_VOICEBANK_ZIP to a .zip path to run it.
TEST_CASE("Real archive: voicebank zip opens, previews and fully verifies", "[zip][integration]") {
  const char* path = std::getenv("LVCE_TEST_VOICEBANK_ZIP");
  if (!path) SKIP("LVCE_TEST_VOICEBANK_ZIP not set");
  const auto start = std::chrono::steady_clock::now();
  auto r = ZipArchive::open(path);
  REQUIRE(r.has_value());
  const auto& ar = *r;
  INFO("entries: " << ar.entries().size());
  const auto pv = make_preview(ar);
  CHECK(pv.looks_like_voicebank);
  CHECK(pv.unsafe_entries.empty());
  std::size_t read = 0;
  for (std::size_t i = 0; i < ar.entries().size(); ++i) {
    const auto& e = ar.entries()[i];
    REQUIRE(e.name_ok);
    if (e.is_directory) continue;
    const auto data = ar.read(i);
    INFO(e.name);
    REQUIRE(data.has_value());  // includes CRC-32 verification of every file
    ++read;
  }
  CHECK(read == pv.file_count);

  // Ground truth for the legacy decoder: where the archive carries both a CP932 header name and a
  // Unicode path, the CP932 reading of the raw bytes must equal the Unicode name.
  std::size_t compared = 0;
  for (const auto& e : ar.entries()) {
    if (e.name_source != NameSource::UnicodeExtraField) continue;
    const auto c = name_candidates(e.raw_name);
    if (!c.cp932) continue;  // this archive may use UTF-8 headers instead
    std::string legacy = *c.cp932;
    std::replace(legacy.begin(), legacy.end(), '\\', '/');
    INFO(e.name);
    CHECK(legacy == e.name);
    ++compared;
  }
  INFO("CP932 names verified against Unicode paths: " << compared);
  const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
  INFO("decoded " << pv.total_size << " bytes in " << ms << " ms");
}
