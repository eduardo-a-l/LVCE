#pragma once
// Internal audio-device abstraction. The rest of LVCE depends on this interface only,
// never directly on PortAudio or RtAudio.
#include <atomic>
#include <chrono>
#include <cstdint>
#include <expected>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace lvce::audio {

struct DeviceInfo {
  int index = -1;  // backend-specific index, valid for StreamConfig::device_index
  std::string name;
  std::string host_api;
  std::uint32_t max_output_channels = 0;
  double default_sample_rate = 0.0;
  bool is_default_output = false;
};

struct StreamConfig {
  double sample_rate = 48000.0;
  std::uint32_t channels = 2;
  std::uint32_t frames_per_buffer = 256;
  int device_index = -1;  // -1: system default output
};

// Real-time render callback. Plain function pointer + user data so that no allocation or
// type-erased wrapper is involved on the audio thread. Must not block, allocate or throw.
struct AudioCallback {
  void (*fn)(void* user, float* interleaved_out, std::uint32_t frames,
             std::uint32_t channels) noexcept = nullptr;
  void* user = nullptr;
};

struct CallbackStats {
  std::uint64_t callbacks = 0;
  std::uint64_t frames = 0;
  std::uint64_t xruns = 0;            // backend-reported underflows/overflows
  std::uint64_t deadline_misses = 0;  // callback took longer than its buffer duration
  std::uint64_t max_callback_ns = 0;
  std::uint64_t total_callback_ns = 0;
  [[nodiscard]] double mean_callback_us() const noexcept {
    return callbacks == 0 ? 0.0 : static_cast<double>(total_callback_ns) / 1000.0 /
                                      static_cast<double>(callbacks);
  }
};

// Written only by the audio thread (single writer), read from any thread. Wait-free.
class CallbackMeter {
 public:
  void set_stream(double sample_rate) noexcept { sample_rate_ = sample_rate; }
  void record(std::chrono::nanoseconds elapsed, std::uint32_t frames, bool xrun) noexcept;
  [[nodiscard]] CallbackStats snapshot() const noexcept;
  void reset() noexcept;

 private:
  double sample_rate_ = 48000.0;
  std::atomic<std::uint64_t> callbacks_{0}, frames_{0}, xruns_{0}, misses_{0}, max_ns_{0},
      total_ns_{0};
};

class AudioDevice {
 public:
  virtual ~AudioDevice() = default;
  [[nodiscard]] virtual std::string_view backend_name() const noexcept = 0;
  [[nodiscard]] virtual std::expected<std::vector<DeviceInfo>, std::string> list_devices() = 0;
  [[nodiscard]] virtual std::expected<void, std::string> open(const StreamConfig& config,
                                                              AudioCallback callback) = 0;
  [[nodiscard]] virtual std::expected<void, std::string> start() = 0;
  virtual void stop() noexcept = 0;
  virtual void close() noexcept = 0;
  [[nodiscard]] virtual CallbackStats stats() const noexcept = 0;
  // Output latency as *reported by the driver/backend* for the open stream, in milliseconds.
  // This is a nominal figure, not a measurement of acoustic round-trip latency.
  [[nodiscard]] virtual std::optional<double> reported_output_latency_ms() const noexcept = 0;
};

// Factories. Return nullptr when the backend was not compiled in.
[[nodiscard]] std::unique_ptr<AudioDevice> make_portaudio_device();
[[nodiscard]] std::unique_ptr<AudioDevice> make_rtaudio_device();
[[nodiscard]] std::unique_ptr<AudioDevice> make_device(std::string_view backend);  // incl. "null"

}  // namespace lvce::audio
