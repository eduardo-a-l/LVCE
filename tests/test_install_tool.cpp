// Tests for the lvce_install command-line tool (run as a real child process).
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <lvce/render/process.hpp>

#include "helpers/zip_builder.hpp"

#ifdef LVCE_INSTALL_TOOL_PATH

using namespace lvce::render;
using lvce::testing::ZipSpec;
using lvce::testing::build_zip;
namespace fs = std::filesystem;
using namespace std::chrono_literals;

namespace {

struct TempDir {
  fs::path path;
  TempDir() {
    static int counter = 0;
    path = fs::temp_directory_path() / ("lvce_it_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) +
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

fs::path write_zip(const TempDir& d, const std::string& name, const std::vector<ZipSpec>& specs) {
  const auto p = d.path / name;
  std::ofstream(p, std::ios::binary) << build_zip(specs);
  return p;
}

std::string utf8(const fs::path& p) {
  const auto u = p.u8string();
  return {reinterpret_cast<const char*>(u.data()), u.size()};
}

ProcessResult run(std::vector<std::string> args) {
  ProcessSpec s;
  s.executable = LVCE_INSTALL_TOOL_PATH;
  s.args = std::move(args);
  s.timeout = 30s;
  return run_process(s);
}

bool has(const std::string& s, const char* part) { return s.find(part) != std::string::npos; }

const std::vector<ZipSpec> kBank = {file("Bank/oto.ini", "a.wav=a,0,0,0,0,0"), file("Bank/a.wav", "RIFF"),
                                    file("Bank/character.txt", "name=X")};

}  // namespace

TEST_CASE("install tool: --preview describes the archive and installs nothing", "[installtool]") {
  TempDir d;
  const auto zip = write_zip(d, "bank.zip", kBank);
  const auto r = run({"--preview", utf8(zip)});
  REQUIRE(r.status == ProcessStatus::Exited);
  CHECK(r.exit_code == 0);
  CHECK(has(r.stdout_text, "3 files"));
  CHECK(has(r.stdout_text, "Looks like a voicebank: yes"));
  CHECK(has(r.stdout_text, "oto.ini       Bank/oto.ini"));
  CHECK(has(r.stdout_text, "top-level folder: Bank"));
  CHECK(has(r.stdout_text, "Suggested folder name: Bank"));
  CHECK_FALSE(has(r.stdout_text, "Installing"));
}

TEST_CASE("install tool: installs into a new folder and strips the root", "[installtool]") {
  TempDir d;
  const auto zip = write_zip(d, "bank.zip", kBank);
  const auto dest = d.path / "my singer";
  const auto r = run({utf8(zip), utf8(dest)});
  REQUIRE(r.status == ProcessStatus::Exited);
  CHECK(r.exit_code == 0);
  CHECK(has(r.stdout_text, "Installed 3 files"));
  CHECK(fs::exists(dest / "oto.ini"));
  CHECK(fs::exists(dest / "a.wav"));

  const auto kept = d.path / "kept";
  const auto r2 = run({utf8(zip), utf8(kept), "--keep-root"});
  CHECK(r2.exit_code == 0);
  CHECK(fs::exists(kept / "Bank" / "oto.ini"));
}

TEST_CASE("install tool: refuses an existing destination", "[installtool]") {
  TempDir d;
  const auto zip = write_zip(d, "bank.zip", kBank);
  fs::create_directories(d.path / "taken");
  std::ofstream(d.path / "taken" / "mine.txt") << "x";
  const auto r = run({utf8(zip), utf8(d.path / "taken")});
  CHECK(r.exit_code == 1);
  CHECK(has(r.stdout_text, "NOT INSTALLED"));
  CHECK(has(r.stdout_text, "already exists"));
  CHECK(fs::exists(d.path / "taken" / "mine.txt"));
}

TEST_CASE("install tool: refuses an unsafe archive and leaves nothing behind", "[installtool]") {
  TempDir d;
  const auto zip = write_zip(d, "evil.zip", {file("good.wav", "g"), file("../evil.txt", "x")});
  const auto dest = d.path / "s";
  const auto r = run({utf8(zip), utf8(dest)});
  CHECK(r.exit_code == 1);
  CHECK(has(r.stdout_text, "UNSAFE: ../evil.txt"));
  CHECK(has(r.stdout_text, "NOT INSTALLED"));
  CHECK_FALSE(fs::exists(dest));
  CHECK_FALSE(fs::exists(d.path / "evil.txt"));
}

TEST_CASE("install tool: file name encoding can be chosen", "[installtool]") {
  TempDir d;
  const auto zip = write_zip(d, "legacy.zip", {file(std::string("\x82\xA0.wav"), "x"), file("oto.ini", "a")});  // CP932 name
  const auto ok = run({utf8(zip), utf8(d.path / "auto")});
  CHECK(ok.exit_code == 0);
  CHECK(has(ok.stdout_text, "detected CP932"));
  CHECK(fs::exists(d.path / "auto" / fs::path(u8"\u3042.wav")));

  const auto forced = run({utf8(zip), utf8(d.path / "bad"), "--names", "utf8"});  // wrong on purpose
  CHECK(forced.exit_code == 1);
  CHECK(has(forced.stdout_text, "UNDECODABLE"));
  CHECK_FALSE(fs::exists(d.path / "bad"));
}

TEST_CASE("install tool: usage and read errors", "[installtool]") {
  TempDir d;
  CHECK(run({}).exit_code == 2);
  CHECK(run({"--bogus"}).exit_code == 2);
  CHECK(run({"only-one-argument.zip"}).exit_code == 2);
  const auto zip = write_zip(d, "bank.zip", kBank);
  CHECK(run({utf8(zip), utf8(d.path / "x"), "--names", "latin1"}).exit_code == 2);

  std::ofstream(d.path / "not.zip") << "this is not a zip file at all, just text padding it out";
  const auto r = run({"--preview", utf8(d.path / "not.zip")});
  CHECK(r.exit_code == 1);
  CHECK(has(r.stdout_text + r.stderr_text, "cannot read the archive"));
  CHECK(run({"--preview", utf8(d.path / "missing.zip")}).exit_code == 1);
}

#else

TEST_CASE("install tool tests need LVCE_BUILD_TOOLS", "[installtool]") { SKIP("lvce_install was not built"); }

#endif
