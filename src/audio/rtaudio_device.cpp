#include <lvce/audio/device.hpp>

#ifdef LVCE_HAVE_RTAUDIO
#include <RtAudio.h>

// Note: written against the RtAudio 5.x API, which reports errors by throwing RtAudioError.
// RtAudio 6 switched to error return codes and will need a small adaptation.
namespace lvce::audio {
namespace {

class RtAudioDevice final : public AudioDevice {
 public:
  ~RtAudioDevice() override { close(); }

  std::string_view backend_name() const noexcept override { return "rtaudio"; }

  std::expected<std::vector<DeviceInfo>, std::string> list_devices() override {
    try {
      RtAudio probe;
      std::vector<DeviceInfo> out;
      const unsigned count = probe.getDeviceCount();
      const unsigned def = count > 0 ? probe.getDefaultOutputDevice() : 0;
      for (unsigned i = 0; i < count; ++i) {
        const RtAudio::DeviceInfo info = probe.getDeviceInfo(i);
        if (!info.probed || info.outputChannels == 0) continue;
        out.push_back(DeviceInfo{static_cast<int>(i), info.name,
                                 RtAudio::getApiDisplayName(probe.getCurrentApi()),
                                 info.outputChannels, static_cast<double>(info.preferredSampleRate),
                                 i == def});
      }
      return out;
    } catch (const std::exception& e) {
      return std::unexpected(std::string(e.what()));
    }
  }

  std::expected<void, std::string> open(const StreamConfig& config,
                                        AudioCallback callback) override {
    if (callback.fn == nullptr) return std::unexpected("null callback");
    try {
      close();
      rt_ = std::make_unique<RtAudio>();
      if (rt_->getDeviceCount() == 0) return std::unexpected("no output device available");
      RtAudio::StreamParameters params;
      params.deviceId = config.device_index >= 0 ? static_cast<unsigned>(config.device_index)
                                                 : rt_->getDefaultOutputDevice();
      params.nChannels = config.channels;
      callback_ = callback;
      channels_ = config.channels;
      meter_.reset();
      meter_.set_stream(config.sample_rate);
      unsigned frames = config.frames_per_buffer;
      rt_->openStream(&params, nullptr, RTAUDIO_FLOAT32,
                      static_cast<unsigned>(config.sample_rate), &frames, &trampoline, this);
      return {};
    } catch (const std::exception& e) {
      rt_.reset();
      return std::unexpected(std::string(e.what()));
    }
  }

  std::expected<void, std::string> start() override {
    if (!rt_) return std::unexpected("stream not open");
    try {
      rt_->startStream();
      return {};
    } catch (const std::exception& e) {
      return std::unexpected(std::string(e.what()));
    }
  }

  void stop() noexcept override {
    try {
      if (rt_ && rt_->isStreamRunning()) rt_->stopStream();
    } catch (...) {
    }
  }

  void close() noexcept override {
    try {
      if (rt_) {
        if (rt_->isStreamRunning()) rt_->stopStream();
        if (rt_->isStreamOpen()) rt_->closeStream();
      }
    } catch (...) {
    }
    rt_.reset();
  }

  CallbackStats stats() const noexcept override { return meter_.snapshot(); }

  std::optional<double> reported_output_latency_ms() const noexcept override {
    try {
      if (!rt_ || !rt_->isStreamOpen()) return std::nullopt;
      const double rate = static_cast<double>(rt_->getStreamSampleRate());
      if (rate <= 0.0) return std::nullopt;
      return static_cast<double>(rt_->getStreamLatency()) / rate * 1000.0;
    } catch (...) {
      return std::nullopt;
    }
  }

 private:
  static int trampoline(void* out, void*, unsigned frames, double, RtAudioStreamStatus status,
                        void* user) {
    auto* self = static_cast<RtAudioDevice*>(user);
    const auto t0 = std::chrono::steady_clock::now();
    self->callback_.fn(self->callback_.user, static_cast<float*>(out), frames, self->channels_);
    self->meter_.record(std::chrono::steady_clock::now() - t0, frames, status != 0);
    return 0;
  }

  std::unique_ptr<RtAudio> rt_;
  AudioCallback callback_;
  std::uint32_t channels_ = 2;
  CallbackMeter meter_;
};

}  // namespace

std::unique_ptr<AudioDevice> make_rtaudio_device() { return std::make_unique<RtAudioDevice>(); }

}  // namespace lvce::audio
#else
namespace lvce::audio {
std::unique_ptr<AudioDevice> make_rtaudio_device() { return nullptr; }
}  // namespace lvce::audio
#endif
