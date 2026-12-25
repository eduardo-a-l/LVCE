#include <lvce/app/outline.hpp>

#include <algorithm>

#include <lvce/lang/compile.hpp>

namespace lvce::app {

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
                             static_cast<std::uint32_t>(t), n.provenance.location.line, n.provenance.location.column});
      }
    }
  }
  std::stable_sort(out.notes.begin(), out.notes.end(),
                   [](const OutlineNote& a, const OutlineNote& b) { return a.start_s < b.start_s; });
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
