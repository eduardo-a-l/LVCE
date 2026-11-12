#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <cmath>

#include <lvce/audio/device.hpp>
#include <lvce/audio/null_device.hpp>
#include <lvce/audio/sine_generator.hpp>

using namespace lvce::audio;

namespace {
void render(void* user, float* out, std::uint32_t frames, std::uint32_t ch) noexcept {
  static_cast<SineGenerator*>(user)->render(out, frames, ch);
}
}  // namespace

TEST_CASE("SineGenerator produces the requested frequency", "[audio]") {
  SineGenerator sine(48000.0, 480.0, 0.5f);
  std::vector<float> buf(48000 * 2);
  sine.render(buf.data(), 48000, 2);
  int crossings = 0;
  for (std::size_t i = 1; i < 48000; ++i) {
    if (buf[(i - 1) * 2] < 0.0f && buf[i * 2] >= 0.0f) ++crossings;
  }
  REQUIRE(crossings == Catch::Approx(480).margin(1));
  float peak = 0.0f;
  for (float v : buf) peak = std::max(peak, std::abs(v));
  REQUIRE(peak == Catch::Approx(0.5f).margin(0.01));
  REQUIRE(buf[0] == buf[1]);  // channels carry the same signal
}

TEST_CASE("NullDevice drives the callback and meters it", "[audio]") {
  NullDevice dev;
  SineGenerator sine(48000.0, 440.0, 0.1f);
  StreamConfig cfg;
  cfg.frames_per_buffer = 256;
  REQUIRE_FALSE(dev.start().has_value());  // not open yet
  REQUIRE(dev.open(cfg, {&render, &sine}).has_value());
  REQUIRE(dev.start().has_value());
  for (int i = 0; i < 10; ++i) {
    const auto& out = dev.pump(256);
    REQUIRE(out.size() == 256u * 2u);
  }
  const auto s = dev.stats();
  REQUIRE(s.callbacks == 10);
  REQUIRE(s.frames == 2560);
  REQUIRE(s.xruns == 0);
}

TEST_CASE("NullDevice rejects invalid configuration", "[audio]") {
  NullDevice dev;
  StreamConfig cfg;
  cfg.channels = 0;
  SineGenerator sine(48000.0, 440.0, 0.1f);
  REQUIRE_FALSE(dev.open(cfg, {&render, &sine}).has_value());
  REQUIRE_FALSE(dev.open(StreamConfig{}, {}).has_value());
}

TEST_CASE("CallbackMeter flags callbacks that exceed their buffer duration", "[audio]") {
  CallbackMeter m;
  m.set_stream(48000.0);  // 256 frames = ~5.33 ms
  m.record(std::chrono::microseconds(100), 256, false);
  m.record(std::chrono::milliseconds(10), 256, true);
  const auto s = m.snapshot();
  REQUIRE(s.callbacks == 2);
  REQUIRE(s.deadline_misses == 1);
  REQUIRE(s.xruns == 1);
  REQUIRE(s.max_callback_ns == 10'000'000);
  m.reset();
  REQUIRE(m.snapshot().callbacks == 0);
}

TEST_CASE("Device factory", "[audio]") {
  REQUIRE(make_device("null") != nullptr);
  REQUIRE(make_device("bogus") == nullptr);
  // Hardware backends may or may not be compiled in; if present they must enumerate without
  // crashing (an error or an empty list is fine on machines without audio hardware).
  for (auto name : {"portaudio", "rtaudio"}) {
    if (auto dev = make_device(name)) {
      REQUIRE(dev->backend_name() == name);
      (void)dev->list_devices();
    }
  }
}
