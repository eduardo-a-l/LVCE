#include <lvce/core/time.hpp>

#include <algorithm>
#include <cmath>

namespace lvce::core {
namespace {

std::int64_t floor_div(std::int64_t a, std::int64_t b) noexcept {  // b > 0
  std::int64_t q = a / b;
  if (a % b != 0 && a < 0) --q;
  return q;
}

}  // namespace

// ---- TempoMap ---------------------------------------------------------------------------

TempoMap::TempoMap() : TempoMap(std::vector<TempoChange>{{Ticks{0}, 120.0}}) {}

TempoMap::TempoMap(std::vector<TempoChange> changes) : changes_(std::move(changes)) {
  start_seconds_.resize(changes_.size());
  double s = 0.0;
  for (std::size_t i = 0; i < changes_.size(); ++i) {
    if (i > 0) {
      const auto span = static_cast<double>((changes_[i].at - changes_[i - 1].at).value);
      s += span * 60.0 / (changes_[i - 1].bpm * static_cast<double>(kTicksPerQuarter));
    }
    start_seconds_[i] = s;
  }
}

std::expected<TempoMap, std::string> TempoMap::create(std::vector<TempoChange> changes) {
  if (changes.empty()) return std::unexpected("tempo map needs at least one tempo");
  if (changes.front().at.value != 0) return std::unexpected("first tempo change must be at tick 0");
  for (std::size_t i = 0; i < changes.size(); ++i) {
    const double bpm = changes[i].bpm;
    if (!std::isfinite(bpm) || bpm <= 0.0 || bpm > 1000.0) {
      return std::unexpected("tempo must be finite and in (0, 1000] BPM");
    }
    if (i > 0 && changes[i].at <= changes[i - 1].at) {
      return std::unexpected("tempo changes must be strictly increasing in position");
    }
  }
  return TempoMap(std::move(changes));
}

std::size_t TempoMap::segment_for_ticks(Ticks t) const noexcept {
  const auto it = std::upper_bound(changes_.begin(), changes_.end(), t,
                                   [](Ticks v, const TempoChange& c) { return v < c.at; });
  return it == changes_.begin() ? 0 : static_cast<std::size_t>(it - changes_.begin()) - 1;
}

std::size_t TempoMap::segment_for_seconds(double s) const noexcept {
  const auto it = std::upper_bound(start_seconds_.begin(), start_seconds_.end(), s);
  return it == start_seconds_.begin() ? 0 : static_cast<std::size_t>(it - start_seconds_.begin()) - 1;
}

double TempoMap::bpm_at(Ticks t) const noexcept { return changes_[segment_for_ticks(t)].bpm; }

Seconds TempoMap::to_seconds(Ticks t) const noexcept {
  const auto i = segment_for_ticks(t);
  const auto span = static_cast<double>((t - changes_[i].at).value);
  return {start_seconds_[i] + span * 60.0 / (changes_[i].bpm * static_cast<double>(kTicksPerQuarter))};
}

Ticks TempoMap::to_ticks(Seconds s) const noexcept {
  const auto i = segment_for_seconds(s.value);
  const double span = (s.value - start_seconds_[i]) * changes_[i].bpm *
                      static_cast<double>(kTicksPerQuarter) / 60.0;
  return {changes_[i].at.value + static_cast<std::int64_t>(std::llround(span))};
}

Frames TempoMap::to_frames(Ticks t, double sample_rate) const noexcept {
  return {static_cast<std::int64_t>(std::llround(to_seconds(t).value * sample_rate))};
}

Ticks TempoMap::frames_to_ticks(Frames f, double sample_rate) const noexcept {
  return to_ticks({static_cast<double>(f.value) / sample_rate});
}

// ---- TimeSignature ----------------------------------------------------------------------

bool TimeSignature::valid() const noexcept {
  const bool den_ok = denominator == 1 || denominator == 2 || denominator == 4 || denominator == 8 ||
                      denominator == 16 || denominator == 32 || denominator == 64;
  return den_ok && numerator >= 1 && numerator <= 255;
}

Ticks TimeSignature::ticks_per_beat() const noexcept {
  return {4 * kTicksPerQuarter / static_cast<std::int64_t>(denominator)};
}

Ticks TimeSignature::ticks_per_bar() const noexcept {
  return {ticks_per_beat().value * static_cast<std::int64_t>(numerator)};
}

// ---- TimeSignatureMap -------------------------------------------------------------------

TimeSignatureMap::TimeSignatureMap() : TimeSignatureMap(std::vector<TimeSignatureChange>{{0, {4, 4}}}) {}

TimeSignatureMap::TimeSignatureMap(std::vector<TimeSignatureChange> changes)
    : changes_(std::move(changes)) {
  start_ticks_.resize(changes_.size());
  std::int64_t t = 0;
  for (std::size_t i = 0; i < changes_.size(); ++i) {
    if (i > 0) {
      t += (changes_[i].bar - changes_[i - 1].bar) * changes_[i - 1].signature.ticks_per_bar().value;
    }
    start_ticks_[i] = t;
  }
}

std::expected<TimeSignatureMap, std::string> TimeSignatureMap::create(
    std::vector<TimeSignatureChange> changes) {
  if (changes.empty()) return std::unexpected("time signature map needs at least one signature");
  if (changes.front().bar != 0) return std::unexpected("first time signature must be at bar 0");
  for (std::size_t i = 0; i < changes.size(); ++i) {
    if (!changes[i].signature.valid()) {
      return std::unexpected("invalid time signature " + std::to_string(changes[i].signature.numerator) +
                             "/" + std::to_string(changes[i].signature.denominator));
    }
    if (i > 0 && changes[i].bar <= changes[i - 1].bar) {
      return std::unexpected("time signature changes must be strictly increasing in bar");
    }
  }
  return TimeSignatureMap(std::move(changes));
}

std::size_t TimeSignatureMap::segment_for_bar(std::int64_t bar) const noexcept {
  const auto it = std::upper_bound(changes_.begin(), changes_.end(), bar,
                                   [](std::int64_t b, const TimeSignatureChange& c) { return b < c.bar; });
  return it == changes_.begin() ? 0 : static_cast<std::size_t>(it - changes_.begin()) - 1;
}

std::size_t TimeSignatureMap::segment_for_ticks(Ticks t) const noexcept {
  const auto it = std::upper_bound(start_ticks_.begin(), start_ticks_.end(), t.value);
  return it == start_ticks_.begin() ? 0 : static_cast<std::size_t>(it - start_ticks_.begin()) - 1;
}

TimeSignature TimeSignatureMap::signature_at_bar(std::int64_t bar) const noexcept {
  return changes_[segment_for_bar(bar)].signature;
}

Ticks TimeSignatureMap::bar_start(std::int64_t bar) const noexcept {
  const auto i = segment_for_bar(bar);
  return {start_ticks_[i] + (bar - changes_[i].bar) * changes_[i].signature.ticks_per_bar().value};
}

BarBeatTick TimeSignatureMap::to_bar_beat_tick(Ticks t) const noexcept {
  const auto i = segment_for_ticks(t);
  const auto& sig = changes_[i].signature;
  const std::int64_t per_bar = sig.ticks_per_bar().value;
  const std::int64_t rel = t.value - start_ticks_[i];
  const std::int64_t bar_in_seg = floor_div(rel, per_bar);
  const std::int64_t in_bar = rel - bar_in_seg * per_bar;
  const std::int64_t per_beat = sig.ticks_per_beat().value;
  return {changes_[i].bar + bar_in_seg, static_cast<std::uint32_t>(in_bar / per_beat), in_bar % per_beat};
}

std::expected<Ticks, std::string> TimeSignatureMap::from_bar_beat_tick(const BarBeatTick& p) const {
  const auto sig = signature_at_bar(p.bar);
  if (p.beat >= sig.numerator) return std::unexpected("beat is outside the bar's time signature");
  if (p.tick < 0 || p.tick >= sig.ticks_per_beat().value) {
    return std::unexpected("tick is outside the beat");
  }
  return Ticks{bar_start(p.bar).value + static_cast<std::int64_t>(p.beat) * sig.ticks_per_beat().value + p.tick};
}

}  // namespace lvce::core
