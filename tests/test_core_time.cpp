#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <lvce/core/time.hpp>

using namespace lvce::core;
using Catch::Approx;

TEST_CASE("tempo map: default is 120 BPM", "[time]") {
  const TempoMap m;
  CHECK(m.to_seconds(Ticks{480}).value == Approx(0.5));
  CHECK(m.to_seconds(Ticks{0}).value == 0.0);
  CHECK(m.bpm_at(Ticks{123456}) == 120.0);
}

TEST_CASE("tempo map: step changes accumulate piecewise", "[time]") {
  const auto m = TempoMap::create({{Ticks{0}, 120.0}, {Ticks{1920}, 60.0}, {Ticks{3840}, 240.0}});
  REQUIRE(m.has_value());
  CHECK(m->to_seconds(Ticks{1920}).value == Approx(2.0));          // 4 quarters at 120
  CHECK(m->to_seconds(Ticks{2400}).value == Approx(3.0));          // +1 quarter at 60
  CHECK(m->to_seconds(Ticks{3840}).value == Approx(6.0));          // +4 quarters at 60
  CHECK(m->to_seconds(Ticks{4320}).value == Approx(6.25));         // +1 quarter at 240
  CHECK(m->bpm_at(Ticks{1919}) == 120.0);
  CHECK(m->bpm_at(Ticks{1920}) == 60.0);  // a change applies from its own tick
  CHECK(m->bpm_at(Ticks{3840}) == 240.0);
}

TEST_CASE("tempo map: negative positions extend the first tempo (pre-roll)", "[time]") {
  const TempoMap m;
  CHECK(m.to_seconds(Ticks{-480}).value == Approx(-0.5));
  CHECK(m.to_ticks(Seconds{-0.5}).value == -480);
}

TEST_CASE("tempo map: ticks and seconds round-trip", "[time]") {
  const auto m = TempoMap::create({{Ticks{0}, 132.5}, {Ticks{1000}, 87.3}, {Ticks{7777}, 200.0}});
  REQUIRE(m.has_value());
  for (std::int64_t t = -960; t <= 40000; t += 13) {
    INFO("tick " << t);
    REQUIRE(m->to_ticks(m->to_seconds(Ticks{t})).value == t);
  }
}

TEST_CASE("tempo map: to_seconds is monotonic across changes", "[time]") {
  const auto m = TempoMap::create({{Ticks{0}, 300.0}, {Ticks{500}, 20.0}, {Ticks{501}, 999.0}});
  REQUIRE(m.has_value());
  double prev = m->to_seconds(Ticks{0}).value;
  for (std::int64_t t = 1; t < 3000; ++t) {
    const double cur = m->to_seconds(Ticks{t}).value;
    REQUIRE(cur > prev);
    prev = cur;
  }
}

TEST_CASE("tempo map: frame conversion", "[time]") {
  const TempoMap m;
  CHECK(m.to_frames(Ticks{480}, 48000.0).value == 24000);
  CHECK(m.to_frames(Ticks{1920}, 44100.0).value == 88200);
  CHECK(m.frames_to_ticks(Frames{24000}, 48000.0).value == 480);
  CHECK(m.frames_to_ticks(Frames{88200}, 44100.0).value == 1920);
}

TEST_CASE("tempo map: invalid maps are rejected", "[time]") {
  CHECK_FALSE(TempoMap::create({}).has_value());
  CHECK_FALSE(TempoMap::create({{Ticks{10}, 120.0}}).has_value());                       // not at 0
  CHECK_FALSE(TempoMap::create({{Ticks{0}, 120.0}, {Ticks{0}, 90.0}}).has_value());      // duplicate
  CHECK_FALSE(TempoMap::create({{Ticks{0}, 120.0}, {Ticks{50}, 90.0}, {Ticks{40}, 80.0}}).has_value());
  CHECK_FALSE(TempoMap::create({{Ticks{0}, 0.0}}).has_value());
  CHECK_FALSE(TempoMap::create({{Ticks{0}, -5.0}}).has_value());
  CHECK_FALSE(TempoMap::create({{Ticks{0}, 1000.5}}).has_value());
  CHECK_FALSE(TempoMap::create({{Ticks{0}, std::nan("")}}).has_value());
  CHECK(TempoMap::create({{Ticks{0}, 1000.0}}).has_value());
}

TEST_CASE("time signature: ticks per beat and bar", "[time]") {
  CHECK(TimeSignature{4, 4}.ticks_per_bar().value == 1920);
  CHECK(TimeSignature{3, 4}.ticks_per_bar().value == 1440);
  CHECK(TimeSignature{6, 8}.ticks_per_beat().value == 240);
  CHECK(TimeSignature{6, 8}.ticks_per_bar().value == 1440);
  CHECK(TimeSignature{7, 16}.ticks_per_bar().value == 840);
  CHECK(TimeSignature{1, 1}.ticks_per_bar().value == 1920);
  CHECK(TimeSignature{1, 64}.ticks_per_beat().value == 30);
  CHECK_FALSE(TimeSignature{4, 3}.valid());
  CHECK_FALSE(TimeSignature{0, 4}.valid());
  CHECK_FALSE(TimeSignature{256, 4}.valid());
  CHECK_FALSE(TimeSignature{4, 128}.valid());
}

TEST_CASE("time signature map: 4/4 default", "[time]") {
  const TimeSignatureMap m;
  CHECK(m.to_bar_beat_tick(Ticks{0}) == BarBeatTick{0, 0, 0});
  CHECK(m.to_bar_beat_tick(Ticks{1920 + 960 + 5}) == BarBeatTick{1, 2, 5});
  CHECK(m.bar_start(3).value == 5760);
}

TEST_CASE("time signature map: meter changes", "[time]") {
  const auto m = TimeSignatureMap::create({{0, {4, 4}}, {2, {3, 4}}, {4, {6, 8}}});
  REQUIRE(m.has_value());
  CHECK(m->bar_start(2).value == 3840);
  CHECK(m->bar_start(3).value == 5280);
  CHECK(m->bar_start(4).value == 6720);
  CHECK(m->bar_start(5).value == 8160);
  CHECK(m->to_bar_beat_tick(Ticks{3840}) == BarBeatTick{2, 0, 0});
  CHECK(m->to_bar_beat_tick(Ticks{3839}) == BarBeatTick{1, 3, 479});
  CHECK(m->to_bar_beat_tick(Ticks{6720 + 240 * 3 + 7}) == BarBeatTick{4, 3, 7});
  CHECK(m->signature_at_bar(3) == TimeSignature{3, 4});
  CHECK(m->signature_at_bar(99) == TimeSignature{6, 8});
}

TEST_CASE("time signature map: ticks and bar/beat/tick round-trip", "[time]") {
  const auto m = TimeSignatureMap::create({{0, {4, 4}}, {3, {7, 8}}, {5, {5, 16}}, {9, {2, 2}}});
  REQUIRE(m.has_value());
  for (std::int64_t t = -4000; t <= 30000; t += 11) {
    INFO("tick " << t);
    const auto p = m->to_bar_beat_tick(Ticks{t});
    const auto back = m->from_bar_beat_tick(p);
    REQUIRE(back.has_value());
    REQUIRE(back->value == t);
  }
}

TEST_CASE("time signature map: negative positions (pre-roll bars)", "[time]") {
  const TimeSignatureMap m;
  CHECK(m.to_bar_beat_tick(Ticks{-1}) == BarBeatTick{-1, 3, 479});
  CHECK(m.to_bar_beat_tick(Ticks{-1920}) == BarBeatTick{-1, 0, 0});
  CHECK(m.to_bar_beat_tick(Ticks{-1921}) == BarBeatTick{-2, 3, 479});
  CHECK(m.bar_start(-1).value == -1920);
}

TEST_CASE("time signature map: out-of-range positions are rejected", "[time]") {
  const auto m = TimeSignatureMap::create({{0, {4, 4}}, {1, {3, 4}}});
  REQUIRE(m.has_value());
  CHECK(m->from_bar_beat_tick({0, 3, 479}).has_value());
  CHECK_FALSE(m->from_bar_beat_tick({1, 3, 0}).has_value());    // 3/4 has beats 0..2
  CHECK_FALSE(m->from_bar_beat_tick({0, 0, 480}).has_value());  // tick beyond the beat
  CHECK_FALSE(m->from_bar_beat_tick({0, 0, -1}).has_value());
}

TEST_CASE("time signature map: invalid maps are rejected", "[time]") {
  CHECK_FALSE(TimeSignatureMap::create({}).has_value());
  CHECK_FALSE(TimeSignatureMap::create({{1, {4, 4}}}).has_value());
  CHECK_FALSE(TimeSignatureMap::create({{0, {4, 4}}, {0, {3, 4}}}).has_value());
  CHECK_FALSE(TimeSignatureMap::create({{0, {4, 3}}}).has_value());
  CHECK_FALSE(TimeSignatureMap::create({{0, {4, 4}}, {2, {3, 4}}, {1, {2, 4}}}).has_value());
}

TEST_CASE("tempo and meter maps agree on a musical position", "[time]") {
  // Bar 2 of 4/4 at 120 BPM starts 4 seconds in.
  const TempoMap tempo;
  const TimeSignatureMap meter;
  CHECK(tempo.to_seconds(meter.bar_start(2)).value == Approx(4.0));
}
