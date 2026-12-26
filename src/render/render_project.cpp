#include <optional>
#include <numeric>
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
  RenderPlan all;
  std::vector<std::string> owners;  // the track of each segment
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
    for (const auto& seg : plan.segments) {
      all.segments.push_back(seg);
      owners.push_back(track.name);
    }
  }

  // Every track together, earliest first, so that the beginning of the song is ready soonest.
  std::vector<std::size_t> order(all.segments.size());
  std::iota(order.begin(), order.end(), std::size_t{0});
  std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) { return all.segments[a].start_s < all.segments[b].start_s; });
  {
    RenderPlan sorted;
    std::vector<std::string> names;
    for (const std::size_t i : order) {
      sorted.segments.push_back(std::move(all.segments[i]));
      names.push_back(std::move(owners[i]));
    }
    all = std::move(sorted);
    owners = std::move(names);
  }

  const auto to_mix = [&all](std::size_t i, const SegmentResult& res) {
    const auto& seg = all.segments[i];
    MixSegment m;
    m.start_s = seg.start_s;
    m.audible_s = seg.audible_s;
    m.fade_in_s = seg.fade_in_s;
    m.gain = seg.gain;
    m.fade_out_s = seg.fade_out_s;
    m.audio = res.audio;
    m.label = seg.alias;
    m.pan = seg.pan;
    return m;
  };
  // Stereo only when something is off centre, so that other songs stay mono.
  MixOptions mix_options = options.mix;
  if (std::any_of(all.segments.begin(), all.segments.end(), [](const RenderSegment& s) { return s.pan != 0.0; })) {
    mix_options.channels = std::max<std::uint16_t>(mix_options.channels, 2);
  }
  double pre_roll = 0, end = 0;
  for (const auto& seg : all.segments) {
    pre_roll = std::max(pre_roll, -seg.start_s);
    end = std::max(end, seg.start_s + seg.audible_s);
  }

  ExecutorOptions exec_options = options.exec;
  std::vector<std::optional<SegmentResult>> finished(all.segments.size());
  std::size_t next_unfinished = 0;
  double sent_s = 0;
  if (options.on_partial) {
    exec_options.on_segment = [&](std::size_t index, const SegmentResult& res) {
      finished[index] = res;
      while (next_unfinished < finished.size() && finished[next_unfinished]) ++next_unfinished;
      if (next_unfinished >= finished.size() || stop.stop_requested()) return;
      const double ready = all.segments[next_unfinished].start_s + pre_roll;
      if (ready - sent_s < options.partial_step_s) return;
      sent_s = ready;
      std::vector<MixSegment> so_far;
      for (std::size_t i = 0; i < finished.size(); ++i) {
        if (finished[i] && finished[i]->audio) so_far.push_back(to_mix(i, *finished[i]));
      }
      // Laid out as the finished mix will be: the same time zero and length.
      MixOptions whole = mix_options;
      whole.least_pre_roll_s = pre_roll;
      whole.least_end_s = end;
      auto mixed = mix(so_far, whole);
      if (mixed.audio.samples.empty()) return;
      options.on_partial(PartialRender{std::move(mixed.audio), pre_roll, ready, pre_roll + end});
    };
  }

  const auto exec = execute_plan(all, resampler, cache, exec_options, stop);
  {
    const auto& plan = all;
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
        add(Sev::Error, "render", "render.segment-failed", "'" + seg.alias + "' could not be rendered: " + res.message, owners[i], seg.note);
      }
      if (res.audio) mix_segments.push_back(to_mix(i, res));
    }
    if (exec.cancelled > 0) add(Sev::Note, "render", "render.cancelled", "rendering was cancelled; the song is incomplete", "");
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
