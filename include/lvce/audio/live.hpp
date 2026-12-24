#pragma once
// Pieces of a live-coding session that do not depend on the language or the renderer: noticing that
// a source file was saved, and replacing the audio of a playing Player at the same musical time.
// Everything here runs on the control thread.
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>

#include <lvce/audio/player.hpp>

namespace lvce::audio {

// Polls a file's contents. A change is reported once, after two consecutive polls read the same new
// text, so that a half-written save is not picked up. A missing, unreadable or empty file is ignored.
class SourceWatcher {
 public:
  SourceWatcher(std::filesystem::path path, std::string current);
  [[nodiscard]] std::optional<std::string> poll();

 private:
  std::filesystem::path path_;
  std::string current_;
  std::optional<std::string> candidate_;
};

struct ClipSwap {
  std::uint64_t old_zero = 0;  // frame of musical time zero in the playing clip
  std::uint64_t new_zero = 0;  // and in the new one
  bool loop = false;           // loop the whole new clip
};

// Fades out, installs `clip`, moves to the same musical time and resumes. If the old clip had
// already finished, the new one starts from the beginning. `wait` is called repeatedly until the
// player is silent (at most `max_waits` times, in case the device stopped calling back).
void swap_clip(Player& player, std::shared_ptr<const Clip> clip, const ClipSwap& swap,
               const std::function<void()>& wait, int max_waits = 500);

}  // namespace lvce::audio
