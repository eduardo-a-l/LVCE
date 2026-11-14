#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <lvce/voicebank/install.hpp>
#include <lvce/voicebank/loader.hpp>
#include <set>

#include "helpers/zip_builder.hpp"

using namespace lvce::voicebank;
using lvce::testing::ZipSpec;
using lvce::testing::build_zip;
namespace fs = std::filesystem;
using Kind = InstallError::Kind;

namespace {

struct TempDir {
  fs::path path;
  TempDir() {
    static int counter = 0;
    path = fs::temp_directory_path() / ("lvce_inst_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) +
                                        "_" + std::to_string(counter++));
    fs::create_directories(path);
  }
  ~TempDir() {
    std::error_code ec;
    fs::remove_all(path, ec);
  }
};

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

std::string slurp(const fs::path& p) {
  std::ifstream f(p, std::ios::binary);
  return {std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>()};
}

// All entries under `root` as '/'-separated UTF-8 relative paths ("dir/" for folders).
std::set<std::string> tree(const fs::path& root) {
  std::set<std::string> out;
  for (const auto& e : fs::recursive_directory_iterator(root)) {
    const auto u = e.path().lexically_relative(root).generic_u8string();
    std::string s(reinterpret_cast<const char*>(u.data()), u.size());
    out.insert(e.is_directory() ? s + "/" : s);
  }
  return out;
}

bool has(const std::string& s, const char* part) { return s.find(part) != std::string::npos; }

// Nothing at all (no destination, no temporary folder) may remain next to `dest`.
void require_clean(const TempDir& d, const fs::path& dest) {
  CHECK_FALSE(fs::exists(dest));
  std::size_t leftovers = 0;
  for (const auto& e : fs::directory_iterator(d.path)) {
    (void)e;
    ++leftovers;
  }
  CHECK(leftovers == 0);
}

InstallError install_fails(const std::string& zip, const fs::path& dest, const InstallOptions& o = {}) {
  auto r = install_zip(open_ok(zip), dest, o);
  REQUIRE_FALSE(r.has_value());
  return r.error();
}

}  // namespace

TEST_CASE("install: writes files and folders with exact contents", "[install]") {
  TempDir d;
  const auto dest = d.path / "singer";
  const auto zip = build_zip({file("Bank/", ""), file("Bank/oto.ini", "a.wav=a,0,0,0,0,0"), file("Bank/sub/", ""),
                              file("Bank/sub/a.wav", std::string("RIFF\0\1\2", 7)), file("Bank/sub/b.frq", "frq")});
  const auto r = install_zip(open_ok(zip), dest);
  REQUIRE(r.has_value());
  CHECK(r->installed_root == dest);
  CHECK(r->files_written == 3);
  CHECK(r->bytes_written == 17 + 7 + 3);
  CHECK(tree(dest) == std::set<std::string>{"oto.ini", "sub/", "sub/a.wav", "sub/b.frq"});  // root "Bank" stripped
  CHECK(slurp(dest / "oto.ini") == "a.wav=a,0,0,0,0,0");
  CHECK(slurp(dest / "sub" / "a.wav") == std::string("RIFF\0\1\2", 7));  // binary-exact, no newline translation
  CHECK(tree(d.path) == std::set<std::string>{"singer/", "singer/oto.ini", "singer/sub/", "singer/sub/a.wav", "singer/sub/b.frq"});
}

TEST_CASE("install: the common root is kept when stripping is disabled", "[install]") {
  TempDir d;
  InstallOptions o;
  o.strip_common_root = false;
  const auto r = install_zip(open_ok(build_zip({file("Bank/oto.ini", "x"), file("Bank/a.wav", "y")})), d.path / "s", o);
  REQUIRE(r.has_value());
  CHECK(tree(d.path / "s") == std::set<std::string>{"Bank/", "Bank/oto.ini", "Bank/a.wav"});
}

TEST_CASE("install: top-level files are not stripped", "[install]") {
  TempDir d;
  const auto r = install_zip(open_ok(build_zip({file("oto.ini", "x"), file("Sub/a.wav", "y")})), d.path / "s");
  REQUIRE(r.has_value());
  CHECK(tree(d.path / "s") == std::set<std::string>{"oto.ini", "Sub/", "Sub/a.wav"});
}

TEST_CASE("install: Unicode names are written correctly", "[install]") {
  TempDir d;
  ZipSpec s = file("\xE9\x87\x8D\xE9\x9F\xB3/\xE3\x81\x82.wav", "data");
  s.flags = 0x800;  // UTF-8 names
  ZipSpec t = file("\xE9\x87\x8D\xE9\x9F\xB3/\xEF\xBD\x98\xE3\x81\x8B.wav", "more");
  t.flags = 0x800;
  const auto r = install_zip(open_ok(build_zip({s, t})), d.path / "s");
  REQUIRE(r.has_value());
  CHECK(tree(d.path / "s") == std::set<std::string>{"\xE3\x81\x82.wav", "\xEF\xBD\x98\xE3\x81\x8B.wav"});
}

TEST_CASE("install: zip-slip and other unsafe names refuse the whole archive", "[install][safety]") {
  for (const char* bad : {"../evil.txt", "ok/../../evil.txt", "/abs/evil.txt", "C:/evil.txt", "a/b:stream", "CON", "dir/nul.txt"}) {
    INFO(bad);
    TempDir d;
    const auto dest = d.path / "s";
    const auto e = install_fails(build_zip({file("good.wav", "g"), file(bad, "x")}), dest);
    CHECK(e.kind == Kind::UnsafeEntries);
    REQUIRE(e.details.size() == 1);
    require_clean(d, dest);  // the good file was not installed either
  }
}

TEST_CASE("install: undecodable names refuse the install and say why", "[install][safety]") {
  ZipOpenOptions o;
  o.names = NameEncoding::Utf8;
  TempDir d;
  const auto ar = open_ok(build_zip({file(std::string("bad\x82\xA0.wav"), "x")}), o);
  const auto r = install_zip(ar, d.path / "s");
  REQUIRE_FALSE(r.has_value());
  CHECK(r.error().kind == Kind::UnsafeEntries);
  CHECK(has(r.error().details[0], "cannot be decoded"));
  require_clean(d, d.path / "s");
}

TEST_CASE("install: symbolic links are skipped, not created", "[install][safety]") {
  ZipSpec link = file("Bank/link", "/etc/passwd");
  link.made_by = static_cast<std::uint16_t>(3 << 8);
  link.ext_attr = 0120777U << 16;
  TempDir d;
  const auto r = install_zip(open_ok(build_zip({file("Bank/a.wav", "x"), link})), d.path / "s");
  REQUIRE(r.has_value());
  CHECK(tree(d.path / "s") == std::set<std::string>{"a.wav"});
  REQUIRE(r->warnings.size() == 1);
  CHECK(has(r->warnings[0], "symbolic link"));
}

TEST_CASE("install: encrypted and unsupported entries refuse the install", "[install]") {
  TempDir d;
  ZipSpec enc = file("secret.wav", "x");
  enc.flags = 1;
  auto e = install_fails(build_zip({file("a.wav", "x"), enc}), d.path / "s");
  CHECK(e.kind == Kind::UnsupportedEntries);
  ZipSpec weird = file("w.wav", "x");
  weird.method = 14;
  e = install_fails(build_zip({weird}), d.path / "s");
  CHECK(e.kind == Kind::UnsupportedEntries);
  require_clean(d, d.path / "s");
}

TEST_CASE("install: destination rules", "[install]") {
  const auto zip = build_zip({file("a.wav", "x")});
  TempDir d;
  // Existing non-empty folder: refused, untouched.
  fs::create_directories(d.path / "taken");
  { std::ofstream(d.path / "taken" / "keep.txt") << "mine"; }
  auto e = install_fails(zip, d.path / "taken");
  CHECK(e.kind == Kind::InvalidDestination);
  CHECK(slurp(d.path / "taken" / "keep.txt") == "mine");
  CHECK(tree(d.path / "taken") == std::set<std::string>{"keep.txt"});

  // Existing file.
  { std::ofstream(d.path / "afile") << "x"; }
  CHECK(install_fails(zip, d.path / "afile").kind == Kind::InvalidDestination);

  // Existing empty folder: accepted.
  fs::create_directories(d.path / "empty");
  REQUIRE(install_zip(open_ok(zip), d.path / "empty").has_value());
  CHECK(slurp(d.path / "empty" / "a.wav") == "x");

  // Missing parents are created.
  REQUIRE(install_zip(open_ok(zip), d.path / "deep" / "er" / "singer").has_value());
  CHECK(fs::exists(d.path / "deep" / "er" / "singer" / "a.wav"));
}

TEST_CASE("install: limits refuse before writing", "[install][limits]") {
  TempDir d;
  const auto zip = build_zip({file("a.wav", std::string(100, 'a')), file("b.wav", std::string(100, 'b'))});
  InstallOptions o;
  o.max_total_size = 150;
  auto e = install_fails(zip, d.path / "s", o);
  CHECK(e.kind == Kind::LimitExceeded);
  o = {};
  o.max_file_size = 99;
  e = install_fails(zip, d.path / "s", o);
  CHECK(e.kind == Kind::LimitExceeded);
  REQUIRE(e.details.size() == 2);
  o = {};
  o.max_entries = 1;
  CHECK(install_fails(zip, d.path / "s", o).kind == Kind::LimitExceeded);
  require_clean(d, d.path / "s");

  o = {};
  o.max_total_size = 200;  // exactly enough
  CHECK(install_zip(open_ok(zip), d.path / "ok", o).has_value());
}

TEST_CASE("install: conflicting names are refused", "[install]") {
  TempDir d;
  auto e = install_fails(build_zip({file("a.wav", "1"), file("a.wav", "2")}), d.path / "s");
  CHECK(e.kind == Kind::Conflict);
  e = install_fails(build_zip({file("Dir/A.wav", "1"), file("dir/a.WAV", "2")}), d.path / "s");  // case-insensitive FS
  CHECK(e.kind == Kind::Conflict);
  e = install_fails(build_zip({file("a", "1"), file("a/b.wav", "2")}), d.path / "s");  // file is a folder too
  CHECK(e.kind == Kind::Conflict);
  e = install_fails(build_zip({file("a", "1"), file("a/b/", "")}), d.path / "s");
  CHECK(e.kind == Kind::Conflict);
  e = install_fails(build_zip({file("x/", ""), file("X", "1")}), d.path / "s");
  CHECK(e.kind == Kind::Conflict);
  require_clean(d, d.path / "s");
}

TEST_CASE("install: a corrupt entry rolls back everything", "[install]") {
  TempDir d;
  ZipSpec bad = file("b.wav", "second");
  bad.crc_override = 0x1234;
  const auto dest = d.path / "s";
  const auto e = install_fails(build_zip({file("a.wav", "first"), bad, file("c.wav", "third")}), dest);
  CHECK(e.kind == Kind::ReadFailed);
  CHECK(has(e.message, "b.wav"));
  CHECK(has(e.message, "CRC-32"));
  require_clean(d, dest);  // 'a.wav' was written to the temporary folder, which is gone
}

TEST_CASE("install: cancellation leaves nothing behind", "[install]") {
  const auto zip = build_zip({file("a.wav", "1"), file("b.wav", "2"), file("c.wav", "3")});
  {
    TempDir d;
    std::stop_source src;
    src.request_stop();
    const auto r = install_zip(open_ok(zip), d.path / "s", {}, src.get_token());
    REQUIRE_FALSE(r.has_value());
    CHECK(r.error().kind == Kind::Cancelled);
    require_clean(d, d.path / "s");
  }
  {
    TempDir d;
    std::stop_source src;
    InstallOptions o;
    o.on_progress = [&](const InstallProgress& p) {
      if (p.files_done == 1) src.request_stop();  // cancel after the first file
    };
    const auto r = install_zip(open_ok(zip), d.path / "s", o, src.get_token());
    REQUIRE_FALSE(r.has_value());
    CHECK(r.error().kind == Kind::Cancelled);
    require_clean(d, d.path / "s");
  }
}

TEST_CASE("install: progress is reported per file", "[install]") {
  TempDir d;
  std::vector<std::string> seen;
  InstallOptions o;
  o.on_progress = [&](const InstallProgress& p) {
    seen.push_back(std::string(p.current) + ":" + std::to_string(p.files_done) + "/" + std::to_string(p.files_total) + ":" +
                   std::to_string(p.bytes_done) + "/" + std::to_string(p.bytes_total));
  };
  REQUIRE(install_zip(open_ok(build_zip({file("a.wav", "12"), file("d/", ""), file("d/b.wav", "345")})), d.path / "s", o).has_value());
  CHECK(seen == std::vector<std::string>{"a.wav:1/2:2/5", "d/b.wav:2/2:5/5"});
}

TEST_CASE("plan_install touches nothing and describes the result", "[install]") {
  const auto ar = open_ok(build_zip({file("Bank/", ""), file("Bank/a.wav", "12"), file("Bank/./sub//b.wav", "345")}));
  const auto plan = plan_install(ar);
  REQUIRE(plan.has_value());
  CHECK(plan->stripped_root == "Bank");
  CHECK(plan->file_count == 2);
  CHECK(plan->total_size == 5);
  std::vector<std::string> rels;
  for (const auto& e : plan->entries) rels.push_back(e.relative_path);
  CHECK(rels == std::vector<std::string>{"a.wav", "sub/b.wav"});  // normalized, root entry dropped
}

TEST_CASE("suggested folder name", "[install]") {
  ZipPreview pv;
  pv.common_root = "Teto Bank";
  CHECK(suggested_folder_name(pv, "download-123") == "Teto Bank");
  pv.common_root.clear();
  CHECK(suggested_folder_name(pv, "download-123") == "download-123");
  CHECK(suggested_folder_name(pv, "a/b:c*") == "a_b_c_");
  CHECK(suggested_folder_name(pv, "..") == "singer");
  CHECK(suggested_folder_name(pv, "") == "singer");
  CHECK(suggested_folder_name(pv, "CON") == "singer");
  CHECK(suggested_folder_name(pv, "name. . ") == "name");
}

// Opt-in: install the real archive and load the result with the voicebank loader.
TEST_CASE("Real archive: install then load as a voicebank", "[install][integration]") {
  const char* path = std::getenv("LVCE_TEST_VOICEBANK_ZIP");
  if (!path) SKIP("LVCE_TEST_VOICEBANK_ZIP not set");
  auto ar = ZipArchive::open(path);
  REQUIRE(ar.has_value());
  TempDir d;
  const auto pv = make_preview(*ar);
  const auto dest = d.path / fs::path(std::u8string(reinterpret_cast<const char8_t*>(suggested_folder_name(pv, "teto").c_str())));
  const auto r = install_zip(*ar, dest);
  REQUIRE(r.has_value());
  CHECK(r->files_written == pv.file_count);

  // Every extracted file is byte-identical to the archive's copy.
  for (std::size_t i = 0; i < ar->entries().size(); ++i) {
    const auto& e = ar->entries()[i];
    if (e.is_directory) continue;
    const auto rel = fs::path(std::u8string(reinterpret_cast<const char8_t*>(e.name.data()), e.name.size()));
    REQUIRE(slurp(dest / rel) == *ar->read(i));
  }
  const auto vb = load_voicebank(dest);
  REQUIRE(vb.has_value());
  CHECK(vb->entry_count() == 358);
  for (const auto& dg : vb->diagnostics) CHECK(dg.severity != Diagnostic::Severity::Error);
}
