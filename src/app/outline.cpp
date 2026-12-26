#include <lvce/app/outline.hpp>

#include <algorithm>

#include <lvce/lang/compile.hpp>
#include <lvce/render/pitch.hpp>
#include <lvce/render/plan.hpp>

namespace lvce::app {
namespace {

// Fills in the pitch curve of every sung note of one track. `notes` are the outline entries
// matching `line`, in the same (time) order.
void draw_pitch(std::vector<render::PitchNote>& line, const std::vector<OutlineNote*>& notes) {
  render::link_pitch_notes(line, render::PlanOptions{}.portamento_ms);
  constexpr double kStep = 0.01;         // seconds; fine enough to show vibrato
  constexpr std::size_t kMost = 2000;    // per note
  for (std::size_t i = 0; i < line.size(); ++i) {
    const double length = line[i].end_s - line[i].onset_s;
    const std::size_t points = std::clamp(static_cast<std::size_t>(length / kStep) + 2, std::size_t{2}, kMost);
    notes[i]->pitch.resize(points);
    for (std::size_t p = 0; p < points; ++p) {
      const double t = line[i].onset_s + length * static_cast<double>(p) / static_cast<double>(points - 1);
      notes[i]->pitch[p] = static_cast<float>(render::pitch_at(line, i, t) / 100.0);
    }
  }
}

}  // namespace

Outline outline_of(const core::Project& project) {
  Outline out;
  core::Ticks last{0};
  for (std::size_t t = 0; t < project.tracks.size(); ++t) {
    for (const auto& part : project.tracks[t].parts) {
      for (const auto& n : part.notes) {
        const core::Ticks start = part.absolute_start(n);
        const core::Ticks end{start.value + n.duration.value};
        last = std::max(last, end);
        out.notes.push_back({project.tempo.to_seconds(start).value, project.tempo.to_seconds(end).value, n.midi_note, n.lyric,
                             static_cast<std::uint32_t>(t), n.provenance.location.line, n.provenance.location.column, {}, n.duration.value});
      }
    }
  }
  for (const auto& track : project.tracks) out.tracks.push_back(track.name);
  std::stable_sort(out.notes.begin(), out.notes.end(),
                   [](const OutlineNote& a, const OutlineNote& b) { return a.start_s < b.start_s; });
  for (std::size_t t = 0; t < project.tracks.size(); ++t) {
    std::vector<render::PitchNote> line;
    std::vector<core::Note> ordered;  // with absolute starts
    for (const auto& part : project.tracks[t].parts) {
      for (core::Note n : part.notes) {
        n.start = part.absolute_start(n);
        ordered.push_back(std::move(n));
      }
    }
    std::stable_sort(ordered.begin(), ordered.end(), [](const core::Note& a, const core::Note& b) { return a.start < b.start; });
    // out.notes is stably sorted too, so a track's entries are in the same order as `ordered`.
    std::vector<OutlineNote*> entries;
    std::size_t next = 0;
    for (OutlineNote& entry : out.notes) {
      if (entry.track != t) continue;
      const core::Note& n = ordered[next++];
      const std::string& sung = n.phonetic_hint ? *n.phonetic_hint : n.lyric;
      if (sung.empty() || sung == "っ" || sung == "ッ") continue;
      const core::Ticks end{n.start.value + n.duration.value};
      line.push_back({n.start, end, entry.start_s, entry.end_s, n.midi_note, false, 0.0, n.vibrato});
      entries.push_back(&entry);
    }
    draw_pitch(line, entries);
  }
  constexpr std::size_t kMaxLines = 20000;  // a very long song keeps a partial grid
  for (std::int64_t bar = 0; out.grid.size() < kMaxLines; ++bar) {
    const core::Ticks begin = project.meter.bar_start(bar);
    const core::Ticks next = project.meter.bar_start(bar + 1);
    const auto beat = static_cast<std::int64_t>(4 * 480 / project.meter.signature_at_bar(bar).denominator);
    for (auto at = begin.value; at < next.value && out.grid.size() < kMaxLines; at += beat) {
      out.grid.push_back({project.tempo.to_seconds(core::Ticks{at}).value, at == begin.value});
    }
    if (next.value >= last.value) {
      out.grid.push_back({project.tempo.to_seconds(next).value, true});
      break;
    }
  }
  return out;
}

bool outline_of_source(const std::string& source, Outline& out) {
  const auto song = lang::compile(source);
  if (song.has_errors()) return false;
  out = outline_of(song.project);
  return true;
}

}  // namespace lvce::app
