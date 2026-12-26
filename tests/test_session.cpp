#include <algorithm>
#include <cmath>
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
  REQUIRE(first.outline.notes.size() == 1);
  CHECK(first.outline.notes[0].midi == 60);
  CHECK(first.outline.notes[0].line == 1);
  REQUIRE(lvce::app::export_wav(*first.clip, root / "out.wav"));
  CHECK(fs::file_size(root / "out.wav") == 44 + first.clip->samples.size() * 2);
  CHECK_FALSE(lvce::app::export_wav(*first.clip, root / "out.wav" / "under-a-file.wav"));
  const auto second = (*session)->build(song, "s.lvce");
  CHECK(second.cached == 1);

  // A lyric the bank does not have: the warning points at its note.
  const auto unknown = (*session)->build("track t { part p {\n  note C4 1/4 \"a\";\n  note C4 1/4 \"zzz\";\n} }", "s.lvce");
  bool placed = false;
  for (const auto& m : unknown.messages) placed = placed || (m.line == 3 && m.column == 3);
  CHECK(placed);
  CHECK(unknown.messages.size() == 1);  // the whole word, once

  // Panned hard left: the song is stereo and the right side is silent.
  CHECK(first.clip->channels == 1);
  const auto panned = (*session)->build("@pan(-100) track t { part p { note C4 1/4 \"a\"; } }", "s.lvce");
  REQUIRE(panned.clip);
  REQUIRE(panned.clip->channels == 2);
  float left = 0, right = 0;
  for (std::size_t i = 0; i + 1 < panned.clip->samples.size(); i += 2) {
    left = std::max(left, std::fabs(panned.clip->samples[i]));
    right = std::max(right, std::fabs(panned.clip->samples[i + 1]));
  }
  CHECK(left > 0.0F);
  CHECK(right == 0.0F);

  // voice("...") sings a track with a neighbouring bank folder.
  fs::create_directories(root / "Other");
  fs::copy_file(root / "bank" / "a.wav", root / "Other" / "b.wav");
  std::ofstream(root / "Other" / "oto.ini", std::ios::binary) << "b.wav=b,0,20,0,10,5\n";
  const auto two = (*session)->build(
      "track one { part p { note C4 1/4 \"a\"; } } track two { voice(\"other\"); part p { note E4 1/4 \"b\"; } }", "s.lvce");
  CHECK(two.complete);
  CHECK(two.messages.empty());
  const auto lost = (*session)->build("track one { part p { note C4 1/4 \"a\"; } } track two { voice(\"nobody\"); part p { note E4 1/4 \"b\"; } }", "s.lvce");
  CHECK_FALSE(lost.complete);
  CHECK(lost.clip);  // the other track still plays
  REQUIRE(lost.messages.size() == 1);
  CHECK(lost.messages[0].text.find("Other") != std::string::npos);  // says what there is
  CHECK_FALSE((*session)->build("track t { voice(\"../bank\"); part p { note C4 1/4 \"a\"; } }", "s.lvce").complete);

  // A long song reports partial results: what is marked ready is what the finished build has.
  std::vector<lvce::app::Progress> parts;
  const auto lengthy = (*session)->build(
      "track t { part p { for i in 0..12 { note C4 1/4 \"a\"; note E4 1/4 \"a\"; } } }\ntrack u { part p { rest 1/1; for i in 0..8 { note G4 1/4 \"a\"; } } }",
      "s.lvce", {}, [&](lvce::app::Progress p) { parts.push_back(std::move(p)); });
  REQUIRE(lengthy.complete);
  REQUIRE(parts.size() >= 3);
  for (const auto& p : parts) {
    REQUIRE(p.build.clip);
    CHECK(p.build.zero == lengthy.zero);
    CHECK(p.build.clip->channels == lengthy.clip->channels);
    CHECK(p.build.clip->samples.size() == lengthy.clip->samples.size());
    CHECK(p.ready_s < p.total_s);
    const auto ready = static_cast<std::size_t>(p.ready_s * lvce::app::Session::kSampleRate) * lengthy.clip->channels;
    REQUIRE(ready <= p.build.clip->samples.size());
    std::size_t different = 0;
    for (std::size_t i = 0; i < ready; ++i) different += p.build.clip->samples[i] != lengthy.clip->samples[i] ? 1 : 0;
    CHECK(different == 0);
  }
  CHECK(parts.back().ready_s > parts.front().ready_s);

  const auto broken = (*session)->build("track t {\n  oops\n}", "s.lvce");
  CHECK_FALSE(broken.clip);
  REQUIRE_FALSE(broken.messages.empty());
  CHECK(broken.messages[0].line >= 2);
  fs::remove_all(root);
}

TEST_CASE("Outline lists notes in seconds with a beat grid to the end of the bar", "[app][outline]") {
  lvce::app::Outline o;
  REQUIRE(lvce::app::outline_of_source("tempo 120; track t { part p { note C4 1/4; rest 1/4; note E4 3/4 \"a\"; } }", o));
  REQUIRE(o.notes.size() == 2);
  CHECK(o.notes[1].start_s == 1.0);
  CHECK(o.notes[1].end_s == 2.5);
  CHECK(o.notes[1].lyric == "a");
  CHECK(o.tracks == std::vector<std::string>{"t"});
  REQUIRE(o.grid.size() == 9);  // two bars of 4/4 and the closing line
  CHECK(o.grid[4].bar);
  CHECK(o.grid.back().time_s == 4.0);
  CHECK_FALSE(lvce::app::outline_of_source("track {", o));
  CHECK(o.notes.size() == 2);

  // The pitch curve glides between touching notes and is flat elsewhere.
  REQUIRE(lvce::app::outline_of_source("tempo 120; track t { part p { note C4 1/4 \"a\"; note E4 1/4 \"a\"; note E4 1/4 \"\"; } }", o));
  REQUIRE(o.notes.size() == 3);
  REQUIRE(o.notes[0].pitch.size() > 2);
  CHECK(o.notes[0].pitch.front() == 60.0F);
  CHECK(o.notes[0].pitch.back() > 61.0F);  // halfway up the glide at the boundary
  CHECK(o.notes[0].pitch.back() < 63.0F);
  CHECK(o.notes[1].pitch.back() == 64.0F);
  CHECK(o.notes[2].pitch.empty());
}

TEST_CASE("Playback starts when rendering will stay ahead", "[app]") {
  CHECK_FALSE(lvce::app::can_start_playing(2.0, 60.0, 0.1));  // too little in hand
  CHECK(lvce::app::can_start_playing(4.0, 60.0, 0.1));        // 1.4 s more to go, 4 s in hand
  CHECK_FALSE(lvce::app::can_start_playing(4.0, 60.0, 2.0));  // 28 s more to go
  CHECK(lvce::app::can_start_playing(40.0, 60.0, 20.0));
}

TEST_CASE("Checking the source while typing", "[app]") {
  const auto good = lvce::app::check_source("track t { part p { note C4 1/4 \"a\"; } }");
  CHECK(good.finished);
  CHECK(good.errors.empty());
  CHECK(good.outline.notes.size() == 1);
  const auto bad = lvce::app::check_source("track t { part p {\n  note H9 1/4;\n} }");
  REQUIRE(bad.errors.size() == 1);
  CHECK(bad.errors[0].line == 2);
  CHECK(bad.outline.notes.empty());
  const auto endless = lvce::app::check_source("track t { part p { while true {} } }");
  CHECK_FALSE(endless.finished);
  CHECK(endless.errors.empty());
}
