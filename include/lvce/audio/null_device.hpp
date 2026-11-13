#pragma once
#include <vector>

#include <lvce/audio/device.hpp>

namespace lvce::audio {

// Offline "device" with no hardware: the caller drives the callback with pump().
// Used for deterministic tests and for exporting without an output device.
class NullDevice final : public AudioDevice {
 public:
  [[nodiscard]] std::string_view backend_name() const noexcept override { return "null"; }
  [[nodiscard]] std::expected<std::vector<DeviceInfo>, std::string> list_devices() override;
  [[nodiscard]] std::expected<void, std::string> open(const StreamConfig& config,
                                                      AudioCallback callback) override;
  [[nodiscard]] std::expected<void, std::string> start() override;
  void stop() noexcept override { running_ = false; }
  void close() noexcept override { running_ = false; opened_ = false; }
  [[nodiscard]] CallbackStats stats() const noexcept override { return meter_.snapshot(); }
  [[nodiscard]] std::optional<double> reported_output_latency_ms() const noexcept override { return std::nullopt; }

  // Renders `frames` frames by invoking the callback once; returns the interleaved buffer.
  [[nodiscard]] const std::vector<float>& pump(std::uint32_t frames);

 private:
  StreamConfig config_;
  AudioCallback callback_;
  CallbackMeter meter_;
  std::vector<float> buffer_;
  bool opened_ = false;
  bool running_ = false;
};

}  // namespace lvce::audio
