#include <lvce/audio/device.hpp>

#ifdef LVCE_HAVE_PORTAUDIO
#include <portaudio.h>

namespace lvce::audio {
namespace {

std::string pa_error(PaError e) { return Pa_GetErrorText(e); }

class PortAudioDevice final : public AudioDevice {
 public:
  ~PortAudioDevice() override {
    close();
    if (initialized_) Pa_Terminate();
  }

  std::string_view backend_name() const noexcept override { return "portaudio"; }

  std::expected<std::vector<DeviceInfo>, std::string> list_devices() override {
    if (auto r = ensure_init(); !r) return std::unexpected(r.error());
    const int count = Pa_GetDeviceCount();
    if (count < 0) return std::unexpected(pa_error(count));
    const PaDeviceIndex def = Pa_GetDefaultOutputDevice();
    std::vector<DeviceInfo> out;
    for (int i = 0; i < count; ++i) {
      const PaDeviceInfo* info = Pa_GetDeviceInfo(i);
      if (info == nullptr || info->maxOutputChannels <= 0) continue;
      const PaHostApiInfo* host = Pa_GetHostApiInfo(info->hostApi);
      out.push_back(DeviceInfo{i, info->name, host ? host->name : "?",
                               static_cast<std::uint32_t>(info->maxOutputChannels),
                               info->defaultSampleRate, i == def});
    }
    return out;
  }

  std::expected<void, std::string> open(const StreamConfig& config,
                                        AudioCallback callback) override {
    if (callback.fn == nullptr) return std::unexpected("null callback");
    if (auto r = ensure_init(); !r) return std::unexpected(r.error());
    close();
    PaStreamParameters params{};
    params.device = config.device_index >= 0 ? config.device_index : Pa_GetDefaultOutputDevice();
    if (params.device == paNoDevice) return std::unexpected("no output device available");
    const PaDeviceInfo* info = Pa_GetDeviceInfo(params.device);
    if (info == nullptr) return std::unexpected("invalid device index");
    params.channelCount = static_cast<int>(config.channels);
    params.sampleFormat = paFloat32;
    params.suggestedLatency = info->defaultLowOutputLatency;
    callback_ = callback;
    meter_.reset();
    meter_.set_stream(config.sample_rate);
    const PaError e = Pa_OpenStream(&stream_, nullptr, &params, config.sample_rate,
                                    config.frames_per_buffer, paNoFlag, &trampoline, this);
    if (e != paNoError) {
      stream_ = nullptr;
      return std::unexpected(pa_error(e));
    }
    channels_ = config.channels;
    return {};
  }

  std::expected<void, std::string> start() override {
    if (stream_ == nullptr) return std::unexpected("stream not open");
    const PaError e = Pa_StartStream(stream_);
    if (e != paNoError) return std::unexpected(pa_error(e));
    return {};
  }

  void stop() noexcept override {
    if (stream_ != nullptr && Pa_IsStreamActive(stream_) == 1) Pa_StopStream(stream_);
  }

  void close() noexcept override {
    if (stream_ != nullptr) {
      Pa_CloseStream(stream_);
      stream_ = nullptr;
    }
  }

  CallbackStats stats() const noexcept override { return meter_.snapshot(); }

  std::optional<double> reported_output_latency_ms() const noexcept override {
    if (stream_ == nullptr) return std::nullopt;
    const PaStreamInfo* info = Pa_GetStreamInfo(stream_);
    if (info == nullptr) return std::nullopt;
    return info->outputLatency * 1000.0;
  }

 private:
  std::expected<void, std::string> ensure_init() {
    if (initialized_) return {};
    const PaError e = Pa_Initialize();
    if (e != paNoError) return std::unexpected(pa_error(e));
    initialized_ = true;
    return {};
  }

  static int trampoline(const void*, void* out, unsigned long frames,
                        const PaStreamCallbackTimeInfo*, PaStreamCallbackFlags flags,
                        void* user) {
    auto* self = static_cast<PortAudioDevice*>(user);
    const auto t0 = std::chrono::steady_clock::now();
    self->callback_.fn(self->callback_.user, static_cast<float*>(out),
                       static_cast<std::uint32_t>(frames), self->channels_);
    self->meter_.record(std::chrono::steady_clock::now() - t0,
                        static_cast<std::uint32_t>(frames), (flags & paOutputUnderflow) != 0);
    return paContinue;
  }

  bool initialized_ = false;
  PaStream* stream_ = nullptr;
  AudioCallback callback_;
  std::uint32_t channels_ = 2;
  CallbackMeter meter_;
};

}  // namespace

std::unique_ptr<AudioDevice> make_portaudio_device() {
  return std::make_unique<PortAudioDevice>();
}

}  // namespace lvce::audio
#else
namespace lvce::audio {
std::unique_ptr<AudioDevice> make_portaudio_device() { return nullptr; }
}  // namespace lvce::audio
#endif
