#pragma once
// External-process runner used by the resampler / wavtool / integrated-renderer adapters.
//
// Guarantees:
//  * Never invoked from the audio callback (it blocks the calling thread).
//  * Arguments are passed as a vector, never through a shell, so no quoting hazards.
//  * Arguments and paths are UTF-8; on Windows they are converted to UTF-16.
//  * stdout and stderr are captured separately, bounded by max_capture_bytes each. Output
//    beyond the bound is discarded but still drained, so a chatty child can never block on a
//    full pipe.
//  * The child (and its descendants) is killed on timeout or cancellation: a process group on
//    POSIX, a kill-on-close job object on Windows.
#include <chrono>
#include <cstddef>
#include <filesystem>
#include <stop_token>
#include <string>
#include <vector>

namespace lvce::render {

struct ProcessSpec {
  // Path to the executable. Not searched on PATH; callers resolve tool locations explicitly.
  std::filesystem::path executable;
  std::vector<std::string> args;  // UTF-8, excluding argv[0]
  std::filesystem::path working_directory;  // empty: inherit the parent's
  std::chrono::milliseconds timeout{0};     // zero: no timeout
  std::size_t max_capture_bytes = 1U << 20;  // per stream
};

enum class ProcessStatus {
  Exited,        // the process ran to completion (see exit_code)
  TimedOut,      // killed because ProcessSpec::timeout elapsed
  Cancelled,     // killed because the stop token was triggered
  FailedToStart  // could not be launched (see error)
};

struct ProcessResult {
  ProcessStatus status = ProcessStatus::FailedToStart;
  // Exit code when status == Exited. On POSIX a process killed by a signal reports 128 + signal.
  // Meaningless otherwise.
  int exit_code = -1;
  std::string stdout_text;  // raw bytes, not decoded
  std::string stderr_text;
  bool output_truncated = false;
  std::chrono::milliseconds elapsed{0};
  std::string error;  // human-readable, set for FailedToStart

  [[nodiscard]] bool succeeded() const noexcept {
    return status == ProcessStatus::Exited && exit_code == 0;
  }
};

// Runs the process to completion, timeout, or cancellation. Blocks the calling thread.
[[nodiscard]] ProcessResult run_process(const ProcessSpec& spec, std::stop_token stop = {});

}  // namespace lvce::render
