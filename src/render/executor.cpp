#include <lvce/render/executor.hpp>

#include <algorithm>
#include <atomic>
#include <map>
#include <mutex>
#include <thread>
#include <unordered_map>

namespace lvce::render {
namespace fs = std::filesystem;

namespace {

std::string kind_name(RenderError::Kind k) {
  switch (k) {
    case RenderError::Kind::InvalidRequest: return "invalid request";
    case RenderError::Kind::NotStarted: return "could not start";
    case RenderError::Kind::ToolFailed: return "tool failed";
    case RenderError::Kind::TimedOut: return "timed out";
    case RenderError::Kind::Cancelled: return "cancelled";
    case RenderError::Kind::OutputMissing: return "no usable output";
  }
  return "error";
}

std::string describe(const RenderError& e) {
  std::string s = kind_name(e.kind) + ": " + e.message;
  if (e.exit_code >= 0) s += " (exit code " + std::to_string(e.exit_code) + ")";
  if (!e.stderr_excerpt.empty()) s += " [" + e.stderr_excerpt.substr(0, 300) + "]";
  return s;
}

struct Job {
  std::size_t first = 0;  // a segment index carrying the request and key
  std::vector<std::size_t> segments;
};

}  // namespace

ExecResult execute_plan(const RenderPlan& plan, Resampler& resampler, RenderCache& cache, const ExecutorOptions& options,
                        std::stop_token stop) {
  ExecResult result;
  result.segments.resize(plan.segments.size());

  // Unique jobs, in order of first appearance.
  std::vector<Job> jobs;
  {
    std::unordered_map<std::string, std::size_t> by_key;
    for (std::size_t i = 0; i < plan.segments.size(); ++i) {
      const auto [it, inserted] = by_key.try_emplace(plan.segments[i].key.canonical, jobs.size());
      if (inserted) jobs.push_back(Job{i, {}});
      jobs[it->second].segments.push_back(i);
    }
  }
  // One lock per sample file (see the header).
  std::map<std::string, std::mutex> sample_locks;
  for (const auto& j : jobs) sample_locks[plan.segments[j.first].request.input_wav.string()];

  std::error_code ec;
  fs::create_directories(cache.work_dir(), ec);

  std::atomic<std::size_t> next{0};
  std::atomic<std::size_t> launched{0};
  std::mutex progress_mutex;
  std::size_t done = 0;

  auto finish = [&](const Job& job, SegmentStatus status, std::shared_ptr<const AudioBuffer> audio, const std::string& message) {
    for (const std::size_t s : job.segments) result.segments[s] = SegmentResult{status, audio, message};  // distinct elements per job
    if (options.on_progress || options.on_segment) {
      std::lock_guard lock(progress_mutex);
      if (options.on_segment) {
        for (const std::size_t s : job.segments) options.on_segment(s, result.segments[s]);
      }
      if (options.on_progress) options.on_progress(ExecProgress{++done, jobs.size()});
    }
  };

  auto run_job = [&](std::size_t index) {
    const Job& job = jobs[index];
    const RenderSegment& seg = plan.segments[job.first];
    if (stop.stop_requested()) return finish(job, SegmentStatus::Cancelled, nullptr, "cancelled");
    if (auto hit = cache.lookup(seg.key)) return finish(job, SegmentStatus::Cached, std::move(hit), {});

    std::lock_guard sample_lock(sample_locks.at(seg.request.input_wav.string()));
    if (auto hit = cache.lookup(seg.key)) return finish(job, SegmentStatus::Cached, std::move(hit), {});  // filled while we waited
    if (stop.stop_requested()) return finish(job, SegmentStatus::Cancelled, nullptr, "cancelled");

    ResamplerRequest request = seg.request;
    request.output_wav = cache.work_dir() / (seg.key.filename_stem() + "_" + std::to_string(index) + ".wav");
    ++launched;
    std::expected<void, RenderError> rendered;
    try {
      rendered = resampler.resample(request, stop);
    } catch (...) {
      std::error_code e;
      fs::remove(request.output_wav, e);
      return finish(job, SegmentStatus::Failed, nullptr, "the resampler threw an exception");
    }
    if (!rendered) {
      std::error_code e;
      fs::remove(request.output_wav, e);
      const auto status = rendered.error().kind == RenderError::Kind::Cancelled ? SegmentStatus::Cancelled : SegmentStatus::Failed;
      return finish(job, status, nullptr, describe(rendered.error()));
    }
    auto decoded = read_wav_file(request.output_wav);
    std::error_code e;
    fs::remove(request.output_wav, e);
    if (!decoded) return finish(job, SegmentStatus::Failed, nullptr, "unreadable resampler output: " + decoded.error());
    if (decoded->frames() == 0) return finish(job, SegmentStatus::Failed, nullptr, "the resampler produced no audio");
    finish(job, SegmentStatus::Rendered, cache.store(seg.key, std::move(*decoded)), {});
  };

  auto worker = [&] {
    for (;;) {
      const std::size_t i = next.fetch_add(1);
      if (i >= jobs.size()) return;
      run_job(i);
    }
  };

  unsigned n = options.jobs != 0 ? options.jobs : std::min(4U, std::max(1U, std::thread::hardware_concurrency()));
  n = static_cast<unsigned>(std::min<std::size_t>(n, std::max<std::size_t>(jobs.size(), 1)));
  std::vector<std::thread> threads;
  for (unsigned t = 1; t < n; ++t) {
    try {
      threads.emplace_back(worker);
    } catch (...) {
      break;  // could not start more threads: the ones we have (and this thread) do the work
    }
  }
  worker();
  for (auto& t : threads) t.join();

  result.renders_launched = launched.load();
  for (const auto& s : result.segments) {
    switch (s.status) {
      case SegmentStatus::Cached: ++result.cached; break;
      case SegmentStatus::Rendered: ++result.rendered; break;
      case SegmentStatus::Failed: ++result.failed; break;
      case SegmentStatus::Cancelled: ++result.cancelled; break;
    }
  }
  return result;
}

}  // namespace lvce::render
