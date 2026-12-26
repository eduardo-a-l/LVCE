#pragma once
// Runs a RenderPlan: for every segment, take the audio from the cache or render it with a
// Resampler, on a small pool of worker threads (spec 6.3). This is all outside the audio callback.
//
//  * segments with an identical RenderKey are rendered once and share the result;
//  * a failure affects only its own segment; the others still render;
//  * jobs that read the same sample file never run at the same time (moresampler writes its analysis
//    next to its input, so concurrent runs on one sample could corrupt it);
//  * cancellation (a std::stop_token) stops launching jobs and is passed to the resampler.
//
// The Resampler's resample() must be safe to call concurrently when more than one job runs
// (ExternalResampler and ToneResampler are: each call is independent).
#include <cstddef>
#include <functional>
#include <memory>
#include <stop_token>
#include <string>
#include <vector>

#include <lvce/render/audio_io.hpp>
#include <lvce/render/backend.hpp>
#include <lvce/render/cache.hpp>
#include <lvce/render/plan.hpp>

namespace lvce::render {

enum class SegmentStatus { Cached, Rendered, Failed, Cancelled };

struct SegmentResult {
  SegmentStatus status = SegmentStatus::Cancelled;
  std::shared_ptr<const AudioBuffer> audio;  // set for Cached and Rendered
  std::string message;                       // why it failed
};

struct ExecProgress {
  std::size_t done = 0;   // unique jobs finished (of any outcome)
  std::size_t total = 0;  // unique jobs
};

struct ExecutorOptions {
  unsigned jobs = 0;  // worker threads; 0 = min(4, hardware threads)
  // Called after each job finishes, from a worker thread, one call at a time.
  std::function<void(const ExecProgress&)> on_progress;
  // Called likewise for every segment as its result is known (before that job's on_progress).
  std::function<void(std::size_t segment, const SegmentResult&)> on_segment{};
};

struct ExecResult {
  std::vector<SegmentResult> segments;  // parallel to RenderPlan::segments
  std::size_t cached = 0;               // counts are of SEGMENTS
  std::size_t rendered = 0;
  std::size_t failed = 0;
  std::size_t cancelled = 0;
  std::size_t renders_launched = 0;  // resampler invocations actually made (unique, uncached jobs)
};

[[nodiscard]] ExecResult execute_plan(const RenderPlan& plan, Resampler& resampler, RenderCache& cache,
                                      const ExecutorOptions& options = {}, std::stop_token stop = {});

}  // namespace lvce::render
