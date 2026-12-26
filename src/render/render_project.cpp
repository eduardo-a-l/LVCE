#include <lvce/render/render_project.hpp>

#include <algorithm>

#include <lvce/phonemizer/phonemizer.hpp>

namespace lvce::render {

SongRenderResult render_project(const core::Project& project, const voicebank::Voicebank& bank, Resampler& resampler, RenderCache& cache,
                                const SongRenderOptions& options, std::stop_token stop) {
  using Sev = SongDiagnostic::Severity;
  SongRenderResult out;
  auto add = [&](Sev sev, std::string stage, std::string code, std::string message, const std::string& track,
                 std::optional<core::EventIdentity> note = std::nullopt) {
    out.diagnostics.push_back(SongDiagnostic{sev, std::move(stage), std::move(code), std::move(message), track, std::move(note)});
  };

  const auto phonemizer = phonemizer::make_phonemizer(options.phonemizer_id);
  if (!phonemizer) {
    add(Sev::Error, "phonemizer", "render.unknown-phonemizer", "unknown phonemizer '" + options.phonemizer_id + "'", "");
    return out;
  }

  std::vector<MixSegment> mix_segments;
  for (const auto& track : project.tracks) {
    if (!options.only_tracks.empty() && std::find(options.only_tracks.begin(), options.only_tracks.end(), track.name) == options.only_tracks.end()) continue;
    if (stop.stop_requested()) {
      add(Sev::Note, "render", "render.cancelled", "rendering was cancelled", track.name);
      break;
    }
    const voicebank::Voicebank* singer = &bank;
    if (track.voicebank_id) {
      if (!options.voices) {
        add(Sev::Warning, "voice", "render.voice-ignored", "voice(\"" + *track.voicebank_id + "\") is not supported here; the default voicebank is used", track.name);
      } else if (const auto found = options.voices(*track.voicebank_id)) {
        singer = *found;
      } else {
        add(Sev::Error, "voice", "render.voice-not-found", "track '" + track.name + "': " + found.error(), track.name);
        ++out.unvoiced_tracks;
        continue;
      }
    }
    const auto phon = phonemizer->phonemize(phonemizer::collect_notes(track), *singer);
    for (const auto& d : phon.diagnostics) {
      add(d.severity == phonemizer::PhonemeDiagnostic::Severity::Note ? Sev::Note : Sev::Warning, "phonemizer", d.code, d.message, track.name, d.note);
    }
    const auto plan = plan_render(project.tempo, phon.events, *singer, options.plan);
    for (const auto& d : plan.diagnostics) {
      add(d.severity == PlanDiagnostic::Severity::Note ? Sev::Note : Sev::Warning, "plan", d.code, d.message, track.name, d.note);
    }
    const auto exec = execute_plan(plan, resampler, cache, options.exec, stop);
    out.segments += plan.segments.size();
    out.cached += exec.cached;
    out.rendered += exec.rendered;
    out.failed += exec.failed;
    out.cancelled += exec.cancelled;
    out.renders_launched += exec.renders_launched;
    for (std::size_t i = 0; i < plan.segments.size(); ++i) {
      const auto& seg = plan.segments[i];
      const auto& res = exec.segments[i];
      if (res.status == SegmentStatus::Failed) {
        add(Sev::Error, "render", "render.segment-failed", "'" + seg.alias + "' could not be rendered: " + res.message, track.name, seg.note);
      }
      if (!res.audio) continue;
      MixSegment m;
      m.start_s = seg.start_s;
      m.audible_s = seg.audible_s;
      m.fade_in_s = seg.fade_in_s;
      m.gain = seg.gain;
      m.fade_out_s = seg.fade_out_s;
      m.audio = res.audio;
      m.label = seg.alias;
      m.pan = seg.pan;
      mix_segments.push_back(std::move(m));
    }
    if (exec.cancelled > 0) add(Sev::Note, "render", "render.cancelled", "rendering was cancelled; this track is incomplete", track.name);
  }

  // Stereo only when something is off centre, so that other songs stay mono.
  MixOptions mix_options = options.mix;
  if (std::any_of(mix_segments.begin(), mix_segments.end(), [](const MixSegment& m) { return m.pan != 0.0; })) {
    mix_options.channels = std::max<std::uint16_t>(mix_options.channels, 2);
  }
  auto mixed = mix(mix_segments, mix_options);
  for (const auto& d : mixed.diagnostics) {
    add(d.severity == MixDiagnostic::Severity::Note ? Sev::Note : Sev::Warning, "mix", d.code, d.message, "");
  }
  out.audio = std::move(mixed.audio);
  out.pre_roll_s = mixed.pre_roll_s;
  out.peak = mixed.peak;
  return out;
}

}  // namespace lvce::render
