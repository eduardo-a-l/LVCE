#pragma once
// Render planning (spec 6, 13): turns phoneme events into per-phoneme resampler jobs, with the
// placement and crossfade data a mixer needs and a cache key for each job.
//
// WHAT IS KNOWN AND WHAT IS ASSUMED. The oto timing model below is the documented UTAU model
// (offset, consonant, cutoff, preutterance, overlap) and matches how OpenUtau's classic path
// treats it, but nothing in this file has been checked against audible output yet: the tests
// verify the geometry's internal consistency, not that it sounds right. In particular:
//  * a note's consonant velocity v scales preutterance and overlap by 2^((100 - v) / 100);
//  * a real resampler returns MORE audio than requested (verified: +22 ms and +55 ms for 500 ms),
//    so `audible_s` says how much of the output to use and the rest is dropped;
//  * LVCE mixes segments itself instead of calling a wavtool (none was available to verify, and
//    OpenUtau also mixes in-process); `request.output_wav` is left for the executor to fill.
//
// Geometry of one phoneme with nominal onset t0, preutterance P, and the next adjacent phoneme
// having preutterance Pn and overlap On (all ms):
//   * the segment starts at t0 - P  (so the sample's preutterance point lands on the beat; for the
//     first note this is BEFORE time zero, see RenderPlan::pre_roll_s);
//   * it is audible until the next segment's crossfade ends: note_end - Pn + On, i.e.
//     audible = P + note_length + (On - Pn); with no adjacent next phoneme, audible = P + length;
//   * it fades in over its own overlap when it follows another phoneme, and out over On;
//   * a NEGATIVE overlap (common in real banks) means no crossfade and a gap: the previous phoneme
//     ends |On| ms before this one starts, and short default fades are used.
// The requested resampler length is `audible` rounded UP to a multiple of the granularity, so small
// edits to neighbours do not change the request and keep the cache valid.
#include <cstdint>
#include <filesystem>
#include <functional>
#include <span>
#include <string>
#include <vector>

#include <lvce/core/model.hpp>
#include <lvce/core/time.hpp>
#include <lvce/phonemizer/phonemizer.hpp>
#include <lvce/render/utau_cli.hpp>
#include <lvce/voicebank/loader.hpp>

namespace lvce::render {

struct PlanOptions {
  // Identity AND version of the backend that will render (e.g. "moresampler 0.8.2"); part of every
  // cache key, so changing the tool invalidates its renders.
  std::string resampler_id;
  int sample_rate = 44100;  // part of the rendering configuration, hence of the key
  std::string flags;        // resampler flags passed with every segment
  double request_granularity_ms = 50.0;
  // Length of the glide between two touching notes, centred on the boundary and limited to half of
  // either note. 0 turns glides off. Rests and overlapping notes never glide.
  double portamento_ms = 80.0;
  double min_audible_ms = 10.0;       // a phoneme masked by its successor is kept at least this long
  double default_fade_in_ms = 5.0;    // after silence
  double default_fade_out_ms = 10.0;  // before silence
  // A string that changes whenever the sample's content might have. Default: size and modification
  // time of the file and of its "<name>_wav.frq". Injectable for tests.
  std::function<std::string(const std::filesystem::path&)> sample_fingerprint;
};

// Cache identity of a rendered segment. `canonical` lists EVERY input that affects the audio the
// resampler produces; `hash` is a 64-bit FNV-1a of it, used for file names. A cache must compare
// `canonical` on a hit, so a hash collision can never return the wrong audio.
struct RenderKey {
  std::string canonical;
  std::uint64_t hash = 0;
  [[nodiscard]] std::string filename_stem() const;  // 16 hex digits
  bool operator==(const RenderKey& other) const { return canonical == other.canonical; }
};

struct RenderSegment {
  core::EventIdentity note;
  std::uint32_t index = 0;  // phoneme index within the note
  std::string alias;
  // Placement, in seconds on the project timeline.
  double onset_s = 0;    // musical onset
  double start_s = 0;    // where the segment's first sample goes (onset - preutterance; may be < 0)
  double audible_s = 0;  // how much of the segment to use, counted from start_s
  double fade_in_s = 0;
  double fade_out_s = 0;
  double gain = 1.0;  // the note's volume, applied when mixing (see plan.cpp)
  double pan = 0.0;   // -1 (left) .. 1 (right), also applied when mixing
  bool follows_previous = false;  // crossfades with the preceding segment
  bool precedes_next = false;     // crossfades with the following segment
  ResamplerRequest request;       // output_wav is empty: the executor chooses it
  RenderKey key;

  [[nodiscard]] double end_s() const noexcept { return start_s + audible_s; }
};

struct PlanDiagnostic {
  enum class Severity { Note, Warning };
  Severity severity = Severity::Warning;
  std::string code;  // "render.sample-missing", ...
  std::string message;
  core::EventIdentity note;
};

struct RenderPlan {
  std::vector<RenderSegment> segments;  // ordered by musical onset (start_s can differ: preutterances vary)
  std::vector<PlanDiagnostic> diagnostics;
  double pre_roll_s = 0;  // how far before time zero the first segment starts (>= 0)
  double end_s = 0;       // end of the last segment
};

// `events` is one track's phoneme events (any order); `bank` is the voicebank they were resolved
// against. Unresolved events and events whose sample file is missing produce no segment (and a
// diagnostic in the second case). Never throws.
[[nodiscard]] RenderPlan plan_render(const core::TempoMap& tempo, std::span<const phonemizer::PhonemeEvent> events,
                                     const voicebank::Voicebank& bank, const PlanOptions& options = {});

// The default sample fingerprint (see PlanOptions).
[[nodiscard]] std::string default_sample_fingerprint(const std::filesystem::path& sample);

}  // namespace lvce::render
