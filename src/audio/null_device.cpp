#include <lvce/audio/null_device.hpp>

namespace lvce::audio {

std::expected<std::vector<DeviceInfo>, std::string> NullDevice::list_devices() {
  return std::vector<DeviceInfo>{
      DeviceInfo{0, "Null output", "null", 2, 48000.0, true},
  };
}

std::expected<void, std::string> NullDevice::open(const StreamConfig& config,
                                                  AudioCallback callback) {
  if (callback.fn == nullptr) return std::unexpected("null callback");
  if (config.channels == 0 || config.sample_rate <= 0.0) {
    return std::unexpected("invalid stream configuration");
  }
  config_ = config;
  callback_ = callback;
  meter_.reset();
  meter_.set_stream(config.sample_rate);
  opened_ = true;
  return {};
}

std::expected<void, std::string> NullDevice::start() {
  if (!opened_) return std::unexpected("stream not open");
  running_ = true;
  return {};
}

const std::vector<float>& NullDevice::pump(std::uint32_t frames) {
  buffer_.assign(static_cast<std::size_t>(frames) * config_.channels, 0.0f);
  if (!running_) return buffer_;
  const auto t0 = std::chrono::steady_clock::now();
  callback_.fn(callback_.user, buffer_.data(), frames, config_.channels);
  meter_.record(std::chrono::steady_clock::now() - t0, frames, false);
  return buffer_;
}

}  // namespace lvce::audio
