#include <lvce/render/pitch.hpp>

#include <algorithm>
#include <cmath>

namespace lvce::render {
namespace {

// Vibrato of one note at time t: starts after its delay, fades in and out, and is over before the
// glide into the next note begins (at `until`).
double vibrato_at(const PitchNote& n, double until, double t) {
  if (!n.vibrato) return 0.0;
  const double start = n.onset_s + std::min(n.vibrato->delay_s, (n.end_s - n.onset_s) / 2.0);
  if (t <= start || t >= until) return 0.0;
  const double envelope = std::min({1.0, (t - start) / 0.15, (until - t) / 0.1});
  return n.vibrato->depth_cents * envelope * std::sin(2.0 * 3.14159265358979323846 * n.vibrato->rate_hz * (t - start));
}

}  // namespace

void link_pitch_notes(std::vector<PitchNote>& line, double portamento_ms) {
  for (std::size_t i = 1; i < line.size(); ++i) {
    PitchNote& n = line[i];
    const PitchNote& before = line[i - 1];
    n.linked = portamento_ms > 0.0 && before.end.value == n.start.value;
    if (n.linked) {
      n.glide_s = std::min({portamento_ms / 2000.0, (before.end_s - before.onset_s) / 2.0, (n.end_s - n.onset_s) / 2.0});
    }
  }
}

double pitch_at(const std::vector<PitchNote>& line, std::size_t at, double t) {
  // Find the note of the phrase that owns t; a glide window belongs to the later note.
  std::size_t i = at;
  while (line[i].linked && t < line[i].onset_s - line[i].glide_s) --i;
  while (i + 1 < line.size() && line[i + 1].linked && t >= line[i + 1].onset_s - line[i + 1].glide_s) ++i;
  const PitchNote& n = line[i];
  const bool glides_on = i + 1 < line.size() && line[i + 1].linked;
  const double until = glides_on ? line[i + 1].onset_s - line[i + 1].glide_s : n.end_s;
  const double cents = n.midi * 100.0;
  if (!n.linked || n.glide_s <= 0.0 || t >= n.onset_s + n.glide_s) return cents + vibrato_at(n, until, t);
  const double x = std::clamp((t - (n.onset_s - n.glide_s)) / (2.0 * n.glide_s), 0.0, 1.0);
  const double from = line[i - 1].midi * 100.0;
  return from + (cents - from) * (0.5 - 0.5 * std::cos(3.14159265358979323846 * x));
}

}  // namespace lvce::render
