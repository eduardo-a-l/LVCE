#include <filesystem>
#include <fstream>

#include <catch2/catch_test_macros.hpp>

#include <lvce/app/session.hpp>
#include <lvce/render/audio_io.hpp>

namespace fs = std::filesystem;
using lvce::app::Session;

TEST_CASE("Session builds audio from source, reuses the cache and reports errors with their place", "[app][session]") {
  const fs::path root = fs::temp_directory_path() / "lvce_session_test";
  fs::remove_all(root);
  fs::create_directories(root / "bank");
  lvce::render::AudioBuffer wave;
  wave.sample_rate = 44100;
  wave.channels = 1;
  wave.samples.assign(4410, 0.25F);
  REQUIRE(lvce::render::write_wav_file(root / "bank" / "a.wav", wave, lvce::render::WavSampleFormat::Pcm16));
  std::ofstream(root / "bank" / "oto.ini", std::ios::binary) << "a.wav=a,0,20,0,10,5\n";

  CHECK_FALSE(Session::open({}));
  CHECK_FALSE(Session::open({root / "bank", root / "no-such-resampler", {}}));
  auto session = Session::open({root / "bank", {}, root / "work"});
  REQUIRE(session);

  const std::string song = "track t { part p { note C4 1/4 \"a\"; } }";
  const auto first = (*session)->build(song, "s.lvce");
  REQUIRE(first.clip);
  CHECK(first.complete);
  CHECK(first.rendered == 1);
  CHECK(first.zero > 0);
  const auto second = (*session)->build(song, "s.lvce");
  CHECK(second.cached == 1);

  const auto broken = (*session)->build("track t {\n  oops\n}", "s.lvce");
  CHECK_FALSE(broken.clip);
  REQUIRE_FALSE(broken.messages.empty());
  CHECK(broken.messages[0].line >= 2);
  fs::remove_all(root);
}
