#pragma once
// What an application needs to turn song source text into playable audio: a voicebank and a
// backend opened once, then build() for every new version of the text. No Qt and no audio device.
// A Session is used by one thread at a time.
#include <cstdint>
#include <expected>
#include <filesystem>
#include <functional>
#include <memory>
#include <stop_token>
#include <string>
#include <vector>

#include <lvce/app/outline.hpp>
#include <lvce/audio/player.hpp>

namespace lvce::app {

struct SessionSettings {
  std::filesystem::path bank;       // voicebank folder
  std::filesystem::path resampler;  // resampler program; empty = the built-in sine tone
  std::filesystem::path work_dir;   // render cache and staged samples; empty = the system temp folder
};

struct Message {
  enum class Severity { Note, Warning, Error };
  Severity severity = Severity::Error;
  std::string text;
  std::uint32_t line = 0;    // 1-based; 0 = not tied to a place in the source
  std::uint32_t column = 0;
};

struct Build {
  std::shared_ptr<const audio::Clip> clip;  // null if nothing could be rendered
  std::uint64_t zero = 0;                   // frame of musical time zero in the clip
  bool complete = false;                    // every planned segment is in the clip
  std::size_t rendered = 0;
  std::size_t cached = 0;
  std::vector<Message> messages;
  Outline outline;  // empty if the source has errors
};

// The source checked without rendering it, for feedback while typing.
struct Check {
  std::vector<Message> errors;  // syntax, type and evaluation errors
  Outline outline;              // filled when there are none
  bool finished = true;         // false: the song is too long to evaluate this often; nothing is known
};
[[nodiscard]] Check check_source(const std::string& source);

// A build still rendering: `build` has the clip so far (of the final length), its zero and the
// outline. Audio up to `ready_s` seconds is final; `total_s` is the length of the whole.
struct Progress {
  Build build;
  double ready_s = 0;
  double total_s = 0;
};

// Whether playback can start now and rendering should stay ahead of it, judging by the rate so far.
[[nodiscard]] bool can_start_playing(double ready_s, double total_s, double elapsed_s);

// Writes a clip as a 16-bit WAV file.
[[nodiscard]] std::expected<void, std::string> export_wav(const audio::Clip& clip, const std::filesystem::path& path);

class Session {
 public:
  static constexpr std::uint32_t kSampleRate = 44100;

  [[nodiscard]] static std::expected<std::unique_ptr<Session>, std::string> open(const SessionSettings& settings);
  ~Session();
  Session(const Session&) = delete;
  Session& operator=(const Session&) = delete;

  // `on_progress`, if given, is called from a rendering thread while a long song is rendered.
  [[nodiscard]] Build build(const std::string& source, const std::string& file_name, std::stop_token stop = {},
                            const std::function<void(Progress)>& on_progress = {});

 private:
  struct Impl;
  explicit Session(std::unique_ptr<Impl> impl);
  std::unique_ptr<Impl> impl_;
};

}  // namespace lvce::app
