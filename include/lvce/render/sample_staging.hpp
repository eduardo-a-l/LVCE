#pragma once
// Staging area for voicebank samples handed to external resamplers.
//
// Why: legacy UTAU resamplers are often ANSI programs that cannot open non-ASCII paths. Verified
// on Windows: moresampler 0.8.2 fails with "audioread failed" on a sample called "_<kana>.wav",
// while straycat-rs copes. Japanese voicebanks are the normal case, so samples are copied to an
// ASCII-only path first.
//
// It also gives per-sample analysis data somewhere to live: moresampler writes its analysis next
// to its input, and a persistent staged copy means that cost is paid once per sample, not once per
// render. The user's voicebank folder is never written to.
#include <expected>
#include <filesystem>
#include <string>

namespace lvce::render {

struct StagedSample {
  std::filesystem::path wav;  // ASCII-only path to the copy
  bool reused = false;        // an earlier staging of the same, unchanged sample was found
};

class SampleStaging {
 public:
  // `root` must itself be an ASCII-only path (stage() reports an error otherwise). It is created
  // on demand.
  explicit SampleStaging(std::filesystem::path root) : root_(std::move(root)) {}

  [[nodiscard]] const std::filesystem::path& root() const noexcept { return root_; }

  // Copies `sample` (and its "<name>_wav.frq" if present) into a folder named after a fingerprint
  // of the source path, size and modification time, so a changed sample gets a new folder and an
  // unchanged one is reused. The copy is built in a temporary folder and renamed into place, so a
  // concurrent or interrupted staging never exposes a half-copied sample.
  [[nodiscard]] std::expected<StagedSample, std::string> stage(const std::filesystem::path& sample) const;

  [[nodiscard]] static bool is_ascii_path(const std::filesystem::path& p);

 private:
  std::filesystem::path root_;
};

}  // namespace lvce::render
