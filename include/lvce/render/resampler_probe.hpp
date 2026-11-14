#pragma once
// Runs ONE real note through an external UTAU-style resampler and checks what comes back. This is
// how the guessed command-line contract (utau_cli.hpp) is verified against real tools. It is a
// diagnostic, not part of the normal render path.
//
// The sample is copied into a private work folder first, because some resamplers write cache files
// next to their input and a user's voicebank folder must not be modified.
#include <chrono>
#include <expected>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include <lvce/render/process.hpp>
#include <lvce/render/wav.hpp>

namespace lvce::render {

struct ResamplerProbeConfig {
  std::filesystem::path resampler;  // the executable under test
  std::filesystem::path bank;       // an installed voicebank folder
  // Alias to render (resolved through prefix.map for the note). Default: "あ", then "a", then the
  // first entry whose sample file exists.
  std::optional<std::string> alias;
  int midi_note = 60;
  double length_ms = 500.0;
  std::string flags;
  std::vector<int> pitch_bend_cents = {0, 0};
  std::chrono::milliseconds timeout{30000};
  // Copy the sample to an ASCII file name ("input.wav") so a tool that cannot open non-ASCII paths
  // is not blamed for the argument layout. Set false to test non-ASCII path handling itself.
  bool ascii_input_name = true;
  std::optional<std::filesystem::path> work_dir;  // default: a fresh folder in the temp directory
};

struct ResamplerProbeReport {
  std::string alias;
  std::filesystem::path sample;  // the bank's own sample (never modified)
  double offset_ms = 0.0, consonant_ms = 0.0, cutoff_ms = 0.0;
  std::vector<std::string> args;
  std::string command_line;  // for reading and copy-paste only
  ProcessResult process;
  std::filesystem::path work_dir;  // kept when something went wrong, removed after a clean pass
  std::filesystem::path output;
  std::optional<WavInfo> wav;
  double expected_f0_hz = 0.0;
  std::vector<std::string> problems;  // the tool did not do its job
  std::vector<std::string> notes;     // suspicious, but not necessarily wrong

  [[nodiscard]] bool ok() const noexcept { return problems.empty(); }
};

// Fails (returns an error) only when the probe cannot be set up: bank unreadable, alias or sample
// missing, work folder not creatable. A misbehaving tool is reported INSIDE the report.
[[nodiscard]] std::expected<ResamplerProbeReport, std::string> run_resampler_probe(
    const ResamplerProbeConfig& config);

}  // namespace lvce::render
