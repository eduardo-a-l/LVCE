#pragma once
// Plays one prepared buffer through an AudioCallback: play, pause, stop, seek, loop, and
// replacement of the buffer while playing.
//
// Threads: exactly one control thread calls the public methods other than process(); the audio
// thread calls only process() (through callback()). process() never blocks, allocates or frees.
// Replaced buffers are kept by the player and released on the control thread, once the audio thread
// can no longer be reading them.
#include <atomic>
#include <cstdint>
#include <memory>
#include <vector>

#include <lvce/audio/device.hpp>

namespace lvce::audio {

struct Clip {
  std::vector<float> samples;  // interleaved, at the sample rate of the stream that plays it
  std::uint32_t channels = 1;
  [[nodiscard]] std::uint64_t frames() const noexcept {
    return channels == 0 ? 0 : samples.size() / channels;
  }
};

class Player {
 public:
  // `ramp_frames`: length of the fade used on play, pause and seek so that they do not click.
  explicit Player(std::uint32_t ramp_frames = 256) noexcept;
  Player(const Player&) = delete;
  Player& operator=(const Player&) = delete;
  // The stream using callback() must be stopped before the player is destroyed.
  ~Player() = default;

  // Replaces the buffer. The position is kept, so a re-rendered song continues where it was.
  void set_clip(std::shared_ptr<const Clip> clip);
  void play() noexcept;  // after the end, starts again from the beginning
  void pause() noexcept;
  void stop() noexcept;  // pause and return to the beginning
  void seek(std::uint64_t frame) noexcept;
  // Loops [start, end) when playback reaches `end`. An empty or reversed range turns looping off.
  // Frames are limited to 32 bits (27 hours at 44.1 kHz). The wrap itself is not faded. Setting a
  // loop after playback has finished does not restart it.
  void set_loop(std::uint64_t start, std::uint64_t end) noexcept;

  [[nodiscard]] bool playing() const noexcept;
  [[nodiscard]] bool finished() const noexcept;  // reached the end of the buffer
  [[nodiscard]] std::uint64_t position() const noexcept;
  // True once the audio thread has faded to silence (or has not produced anything yet).
  [[nodiscard]] bool silent() const noexcept { return silent_.load(); }
  // Releases replaced buffers that are no longer in use; returns how many are still held.
  std::size_t collect();

  void process(float* interleaved_out, std::uint32_t frames, std::uint32_t channels) noexcept;
  [[nodiscard]] AudioCallback callback() noexcept;

 private:
  static constexpr std::uint64_t kNoSeek = ~std::uint64_t{0};

  struct Retired {
    std::shared_ptr<const Clip> clip;
    std::uint64_t sequence;  // callback sequence number observed after the replacement
  };

  std::shared_ptr<const Clip> owned_;  // control thread
  std::vector<Retired> retired_;       // control thread

  std::atomic<const Clip*> clip_{nullptr};
  std::atomic<std::uint64_t> sequence_{0};  // odd while process() is running
  std::atomic<bool> want_play_{false};
  std::atomic<bool> ended_{false};
  std::atomic<bool> silent_{true};
  std::atomic<std::uint64_t> seek_{kNoSeek};
  std::atomic<std::uint64_t> loop_{0};  // start << 32 | end; 0 = off
  std::atomic<std::uint64_t> position_{0};

  float gain_ = 0.0f;  // audio thread
  float step_;
};

}  // namespace lvce::audio
