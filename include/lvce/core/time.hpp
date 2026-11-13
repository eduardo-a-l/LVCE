#pragma once
// Musical time (spec 9, 13). Musical time, audio time and frame time are different domains and
// have different types so they cannot be mixed by accident. Acoustic onset (preutterance) and
// render deadlines are separate concepts layered on top of these and are NOT modeled here.
#include <compare>
#include <cstdint>
#include <expected>
#include <string>
#include <vector>

namespace lvce::core {

inline constexpr std::int64_t kTicksPerQuarter = 480;

// Position or duration in musical time (ticks at kTicksPerQuarter per quarter note).
struct Ticks {
  std::int64_t value = 0;
  constexpr auto operator<=>(const Ticks&) const = default;
  constexpr Ticks operator+(Ticks o) const noexcept { return {value + o.value}; }
  constexpr Ticks operator-(Ticks o) const noexcept { return {value - o.value}; }
};

// Wall-clock time in seconds, derived from musical time through a TempoMap.
struct Seconds {
  double value = 0.0;
  constexpr auto operator<=>(const Seconds&) const = default;
};

// Audio frame index at some sample rate. The rate is not part of the type; it belongs to the
// stream or render configuration that produced the value.
struct Frames {
  std::int64_t value = 0;
  constexpr auto operator<=>(const Frames&) const = default;
};

struct TempoChange {
  Ticks at;
  double bpm = 120.0;  // quarter notes per minute
};

// Piecewise-constant tempo (step changes; ramps are not supported yet). The first change is at
// tick 0 and its tempo is extended backwards for negative positions (pre-roll).
class TempoMap {
 public:
  TempoMap();  // 120 BPM throughout
  // Requires: non-empty, first change at tick 0, strictly increasing positions, finite BPM in
  // (0, 1000].
  [[nodiscard]] static std::expected<TempoMap, std::string> create(std::vector<TempoChange> changes);

  [[nodiscard]] const std::vector<TempoChange>& changes() const noexcept { return changes_; }
  [[nodiscard]] double bpm_at(Ticks t) const noexcept;
  [[nodiscard]] Seconds to_seconds(Ticks t) const noexcept;
  // Nearest tick to the given time.
  [[nodiscard]] Ticks to_ticks(Seconds s) const noexcept;
  [[nodiscard]] Frames to_frames(Ticks t, double sample_rate) const noexcept;
  [[nodiscard]] Ticks frames_to_ticks(Frames f, double sample_rate) const noexcept;

 private:
  explicit TempoMap(std::vector<TempoChange> changes);
  [[nodiscard]] std::size_t segment_for_ticks(Ticks t) const noexcept;
  [[nodiscard]] std::size_t segment_for_seconds(double s) const noexcept;

  std::vector<TempoChange> changes_;
  std::vector<double> start_seconds_;  // start_seconds_[i] = time at changes_[i].at
};

struct TimeSignature {
  std::uint32_t numerator = 4;
  std::uint32_t denominator = 4;  // 1, 2, 4, 8, 16, 32 or 64
  constexpr bool operator==(const TimeSignature&) const = default;
  [[nodiscard]] bool valid() const noexcept;
  [[nodiscard]] Ticks ticks_per_beat() const noexcept;  // beat = 1/denominator note
  [[nodiscard]] Ticks ticks_per_bar() const noexcept;
};

struct TimeSignatureChange {
  std::int64_t bar = 0;  // 0-based bar at which the signature takes effect
  TimeSignature signature;
};

// Position as bar / beat / tick-within-beat, all 0-based.
struct BarBeatTick {
  std::int64_t bar = 0;
  std::uint32_t beat = 0;
  std::int64_t tick = 0;
  constexpr bool operator==(const BarBeatTick&) const = default;
};

// Meter changes happen on bar boundaries. The first entry is at bar 0 and is extended
// backwards for negative positions.
class TimeSignatureMap {
 public:
  TimeSignatureMap();  // 4/4 throughout
  // Requires: non-empty, first change at bar 0, strictly increasing bars, valid signatures.
  [[nodiscard]] static std::expected<TimeSignatureMap, std::string> create(
      std::vector<TimeSignatureChange> changes);

  [[nodiscard]] const std::vector<TimeSignatureChange>& changes() const noexcept { return changes_; }
  [[nodiscard]] TimeSignature signature_at_bar(std::int64_t bar) const noexcept;
  [[nodiscard]] Ticks bar_start(std::int64_t bar) const noexcept;
  [[nodiscard]] BarBeatTick to_bar_beat_tick(Ticks t) const noexcept;
  // Fails if beat/tick fall outside the bar's signature.
  [[nodiscard]] std::expected<Ticks, std::string> from_bar_beat_tick(const BarBeatTick& p) const;

 private:
  explicit TimeSignatureMap(std::vector<TimeSignatureChange> changes);
  [[nodiscard]] std::size_t segment_for_bar(std::int64_t bar) const noexcept;
  [[nodiscard]] std::size_t segment_for_ticks(Ticks t) const noexcept;

  std::vector<TimeSignatureChange> changes_;
  std::vector<std::int64_t> start_ticks_;  // tick at which each change's first bar starts
};

}  // namespace lvce::core
