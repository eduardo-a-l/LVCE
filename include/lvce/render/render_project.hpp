#pragma once
// The whole audio pipeline for a project: phonemize each track, plan, render (with the cache), and
// mix everything into one buffer. This is the function behind `lvce_render` and, later, behind
// export (spec 16.4). It runs outside the audio callback.
//
// A track that says `voice("name")` is sung by the bank SongRenderOptions::voices returns for
// that name; every other track uses the default bank.
#include <cstddef>
#include <expected>
#include <functional>
#include <optional>
#include <stop_token>
#include <string>
#include <vector>

#include <lvce/core/model.hpp>
#include <lvce/render/audio_io.hpp>
#include <lvce/render/backend.hpp>
#include <lvce/render/cache.hpp>
#include <lvce/render/executor.hpp>
#include <lvce/render/mixer.hpp>
#include <lvce/render/plan.hpp>
#include <lvce/voicebank/loader.hpp>

namespace lvce::render {

// The song with only the earliest part rendered. Up to `ready_s` (seconds from the start of the
// audio) it is what the finished render will be; it has the finished length, the rest still filling in.
struct PartialRender {
  AudioBuffer audio;
  double pre_roll_s = 0;
  double ready_s = 0;
  double total_s = 0;
};

struct SongRenderOptions {
  std::string phonemizer_id = "ja-cv";
  PlanOptions plan;  // set resampler_id: it is part of every cache key
  ExecutorOptions exec;
  MixOptions mix;
  std::vector<std::string> only_tracks;  // render just these tracks (by name); empty = all
  // If set, called from a rendering thread each time another `partial_step_s` of the song is ready,
  // while some of it is not. Segments are rendered in order of time.
  std::function<void(PartialRender)> on_partial{};
  double partial_step_s = 2.0;
  // Looks up the bank a track names. Unset: voice() is ignored with a warning.
  std::function<std::expected<const voicebank::Voicebank*, std::string>(const std::string&)> voices{};
};

struct SongDiagnostic {
  enum class Severity { Note, Warning, Error };
  Severity severity = Severity::Warning;
  std::string stage;  // "phonemizer", "plan", "render" or "mix"
  std::string code;
  std::string message;
  std::string track;
  std::optional<core::EventIdentity> note;  // the note it is about, if it is about one
};

struct SongRenderResult {
  AudioBuffer audio;      // all tracks mixed; time zero is at pre_roll_s into the buffer
  double pre_roll_s = 0;
  double peak = 0;
  std::vector<SongDiagnostic> diagnostics;
  // Totals over all tracks (segments).
  std::size_t segments = 0;
  std::size_t cached = 0;
  std::size_t rendered = 0;
  std::size_t failed = 0;
  std::size_t cancelled = 0;
  std::size_t renders_launched = 0;
  std::size_t unvoiced_tracks = 0;  // left out because their voicebank could not be found

  // True when every track and planned segment is in the output (nothing missing, failed or cancelled).
  [[nodiscard]] bool complete() const noexcept { return failed == 0 && cancelled == 0 && unvoiced_tracks == 0; }
};

[[nodiscard]] SongRenderResult render_project(const core::Project& project, const voicebank::Voicebank& bank, Resampler& resampler,
                                              RenderCache& cache, const SongRenderOptions& options = {}, std::stop_token stop = {});

}  // namespace lvce::render
