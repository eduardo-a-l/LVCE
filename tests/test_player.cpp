#include <atomic>
#include <filesystem>
#include <fstream>
#include <memory>
#include <thread>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include <lvce/audio/live.hpp>
#include <lvce/audio/null_device.hpp>
#include <lvce/audio/player.hpp>

using lvce::audio::Clip;
using lvce::audio::Player;

namespace {
std::shared_ptr<const Clip> ramp_clip(int frames, std::uint32_t channels = 1) {
  auto c = std::make_shared<Clip>();
  c->channels = channels;
  for (int f = 0; f < frames; ++f)
    for (std::uint32_t ch = 0; ch < channels; ++ch) c->samples.push_back(static_cast<float>(f + 1));
  return c;
}
std::vector<float> run(Player& p, std::uint32_t frames, std::uint32_t channels = 1) {
  std::vector<float> out(frames * channels, -1.0f);
  p.process(out.data(), frames, channels);
  return out;
}
using V = std::vector<float>;
}  // namespace

TEST_CASE("Player is silent until play, then plays and finishes", "[player]") {
  Player p(1);
  CHECK(run(p, 2) == V{0, 0});
  p.set_clip(ramp_clip(3));
  CHECK(run(p, 2) == V{0, 0});
  p.play();
  CHECK(p.playing());
  CHECK(run(p, 5) == V{1, 2, 3, 0, 0});
  CHECK(p.finished());
  CHECK_FALSE(p.playing());
  p.play();  // starts over
  CHECK_FALSE(p.finished());
  CHECK(run(p, 2) == V{1, 2});
}

TEST_CASE("Player pause, seek, stop and mono to stereo", "[player]") {
  Player p(1);
  p.set_clip(ramp_clip(10));
  p.play();
  CHECK(run(p, 2, 2) == V{1, 1, 2, 2});
  p.pause();
  CHECK(run(p, 2) == V{0, 0});
  CHECK(p.position() == 2);
  p.seek(7);
  CHECK(p.position() == 7);
  p.play();
  CHECK(run(p, 2) == V{8, 9});
  p.stop();
  CHECK(run(p, 3) == V{0, 0, 0});
  CHECK(p.position() == 0);
  p.seek(1000);
  run(p, 1);
  CHECK(p.position() == 10);
}

TEST_CASE("Player fades in and out", "[player]") {
  Player p(4);
  auto c = std::make_shared<Clip>();
  c->samples.assign(32, 1.0f);
  p.set_clip(c);
  p.play();
  CHECK(run(p, 5) == V{0.25f, 0.5f, 0.75f, 1, 1});
  p.pause();
  CHECK(run(p, 5) == V{0.75f, 0.5f, 0.25f, 0, 0});
}

TEST_CASE("Player fades out before a seek made during playback", "[player]") {
  Player p(2);
  p.set_clip(ramp_clip(20));
  p.play();
  run(p, 4);
  p.seek(10);
  const auto out = run(p, 6);
  CHECK(out[0] == 2.5f);  // frame 5 at half gain
  CHECK(out[1] == 0.0f);
  CHECK(out[2] == 5.5f);  // frame 11 at half gain
  CHECK(out[3] == 12.0f);
}

TEST_CASE("Player loops a region", "[player]") {
  Player p(1);
  p.set_clip(ramp_clip(5));
  p.set_loop(1, 3);
  p.play();
  CHECK(run(p, 7) == V{1, 2, 3, 2, 3, 2, 3});
  CHECK_FALSE(p.finished());
  p.set_loop(3, 3);  // off
  CHECK(run(p, 4) == V{4, 5, 0, 0});
  CHECK(p.finished());
}

TEST_CASE("Player keeps the position when the buffer is replaced", "[player]") {
  Player p(1);
  p.set_clip(ramp_clip(8));
  p.play();
  run(p, 3);
  auto louder = std::make_shared<Clip>();
  louder->samples.assign(8, 100.0f);
  p.set_clip(louder);
  CHECK(p.collect() == 0);
  CHECK(run(p, 2) == V{100, 100});
  CHECK(p.position() == 5);
  p.set_clip(ramp_clip(2));  // shorter than the position
  CHECK(run(p, 2) == V{0, 0});
  CHECK(p.finished());
}

TEST_CASE("Player runs through a device callback", "[player]") {
  lvce::audio::NullDevice device;
  Player p(1);
  p.set_clip(ramp_clip(4));
  REQUIRE(device.open({44100.0, 2, 4, -1}, p.callback()));
  REQUIRE(device.start());
  p.play();
  CHECK(device.pump(2) == V{1, 1, 2, 2});
}

TEST_CASE("Player buffer replacement is safe while another thread plays", "[player]") {
  Player p(8);
  p.set_clip(ramp_clip(512, 2));
  p.set_loop(0, 512);
  p.play();
  std::atomic<bool> done{false};
  std::thread audio([&] {
    std::vector<float> out(128);
    while (!done.load()) p.process(out.data(), 64, 2);
  });
  for (int i = 0; i < 2000; ++i) {
    p.set_clip(ramp_clip(1 + i % 700, 1 + static_cast<std::uint32_t>(i % 2)));
    if (i % 7 == 0) p.seek(static_cast<std::uint64_t>(i % 300));
    if (i % 11 == 0) p.pause();
    if (i % 13 == 0) p.play();
  }
  done.store(true);
  audio.join();
  CHECK(p.collect() == 0);
}

TEST_CASE("SourceWatcher reports a saved change once it has settled", "[live]") {
  const auto path = std::filesystem::temp_directory_path() / "lvce_watch_test.lvce";
  const auto write = [&](const char* text) { std::ofstream(path, std::ios::binary) << text; };
  write("one");
  lvce::audio::SourceWatcher w(path, "one");
  CHECK_FALSE(w.poll());
  write("tw");
  CHECK_FALSE(w.poll());
  write("two");  // still being written: waits again
  CHECK_FALSE(w.poll());
  CHECK(w.poll() == "two");
  CHECK_FALSE(w.poll());
  write("");
  CHECK_FALSE(w.poll());
  CHECK_FALSE(w.poll());
  std::filesystem::remove(path);
  CHECK_FALSE(w.poll());
  write("one");
  CHECK_FALSE(w.poll());
  CHECK(w.poll() == "one");
  std::filesystem::remove(path);
}

TEST_CASE("swap_clip keeps the musical time when the pre-roll changes", "[live]") {
  Player p(1);
  p.set_clip(ramp_clip(20));
  p.play();
  run(p, 6);
  lvce::audio::swap_clip(p, ramp_clip(30), {2, 5, false}, [&] { run(p, 1); });
  CHECK(p.playing());
  CHECK(run(p, 2) == V{10, 11});  // was at frame 6, zero moved by +3
}

TEST_CASE("swap_clip restarts after the end and wraps a loop that became shorter", "[live]") {
  Player p(1);
  p.set_clip(ramp_clip(3));
  p.play();
  run(p, 5);
  REQUIRE(p.finished());
  lvce::audio::swap_clip(p, ramp_clip(4), {}, [&] { run(p, 1); });
  CHECK(run(p, 2) == V{1, 2});

  lvce::audio::swap_clip(p, ramp_clip(2), {0, 0, true}, [&] { run(p, 1); });
  CHECK(run(p, 5) == V{1, 2, 1, 2, 1});
}

TEST_CASE("swap_clip does not hang when the device stops calling back", "[live]") {
  Player p(64);
  p.set_clip(ramp_clip(100));
  p.play();
  run(p, 4);
  int waits = 0;
  lvce::audio::swap_clip(p, ramp_clip(10), {}, [&] { ++waits; }, 3);
  CHECK(waits == 3);
  CHECK(p.playing());
}

TEST_CASE("Turning the loop on after the end does not restart playback", "[audio][player]") {
  auto clip = std::make_shared<lvce::audio::Clip>();
  clip->samples.assign(100, 0.5F);
  lvce::audio::Player player(1);
  player.set_clip(clip);
  player.play();
  std::vector<float> out(64);
  for (int i = 0; i < 4; ++i) player.process(out.data(), 64, 1);
  REQUIRE(player.finished());
  player.set_loop(0, clip->frames());
  for (int i = 0; i < 4; ++i) {
    player.process(out.data(), 64, 1);
    CHECK(out == std::vector<float>(64, 0.0F));
  }
  CHECK(player.finished());
  CHECK_FALSE(player.playing());
  player.play();  // starts over, now looping
  for (int i = 0; i < 4; ++i) player.process(out.data(), 64, 1);
  CHECK(player.playing());
  CHECK(out.back() == 0.5F);
}
