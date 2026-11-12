#include <lvce/audio/device.hpp>

namespace lvce::audio {

void CallbackMeter::record(std::chrono::nanoseconds elapsed, std::uint32_t frames,
                           bool xrun) noexcept {
  const auto ns = static_cast<std::uint64_t>(elapsed.count() < 0 ? 0 : elapsed.count());
  constexpr auto relaxed = std::memory_order_relaxed;
  callbacks_.store(callbacks_.load(relaxed) + 1, relaxed);
  frames_.store(frames_.load(relaxed) + frames, relaxed);
  total_ns_.store(total_ns_.load(relaxed) + ns, relaxed);
  if (ns > max_ns_.load(relaxed)) max_ns_.store(ns, relaxed);
  if (xrun) xruns_.store(xruns_.load(relaxed) + 1, relaxed);
  const double budget_ns = static_cast<double>(frames) / sample_rate_ * 1e9;
  if (static_cast<double>(ns) > budget_ns) misses_.store(misses_.load(relaxed) + 1, relaxed);
}

CallbackStats CallbackMeter::snapshot() const noexcept {
  constexpr auto relaxed = std::memory_order_relaxed;
  CallbackStats s;
  s.callbacks = callbacks_.load(relaxed);
  s.frames = frames_.load(relaxed);
  s.xruns = xruns_.load(relaxed);
  s.deadline_misses = misses_.load(relaxed);
  s.max_callback_ns = max_ns_.load(relaxed);
  s.total_callback_ns = total_ns_.load(relaxed);
  return s;
}

void CallbackMeter::reset() noexcept {
  constexpr auto relaxed = std::memory_order_relaxed;
  callbacks_.store(0, relaxed);
  frames_.store(0, relaxed);
  xruns_.store(0, relaxed);
  misses_.store(0, relaxed);
  max_ns_.store(0, relaxed);
  total_ns_.store(0, relaxed);
}

}  // namespace lvce::audio
