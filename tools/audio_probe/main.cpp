// lvce_audio_probe: lists output devices and plays a test tone through a chosen backend,
// reporting callback timing statistics. Prototype for the PortAudio vs RtAudio evaluation.
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>
#include <thread>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include <lvce/audio/device.hpp>
#include <lvce/audio/null_device.hpp>
#include <lvce/audio/sine_generator.hpp>

namespace {

void render(void* user, float* out, std::uint32_t frames, std::uint32_t channels) noexcept {
  static_cast<lvce::audio::SineGenerator*>(user)->render(out, frames, channels);
}

void usage() {
  std::cout << "usage: lvce_audio_probe [--backend portaudio|rtaudio|null] [--list]\n"
               "       [--seconds N] [--device INDEX] [--rate HZ] [--buffer FRAMES] [--freq HZ]\n";
}

}  // namespace

int main(int argc, char** argv) {
#ifdef _WIN32
  SetConsoleOutputCP(CP_UTF8);  // device names are UTF-8; only affects real consoles
#endif
  std::string backend = "portaudio";
  bool list_only = false;
  double seconds = 2.0, freq = 440.0;
  lvce::audio::StreamConfig cfg;
  for (int i = 1; i < argc; ++i) {
    const std::string a = argv[i];
    auto next = [&]() -> const char* { return i + 1 < argc ? argv[++i] : "0"; };
    if (a == "--backend") backend = next();
    else if (a == "--list") list_only = true;
    else if (a == "--seconds") seconds = std::atof(next());
    else if (a == "--device") cfg.device_index = std::atoi(next());
    else if (a == "--rate") cfg.sample_rate = std::atof(next());
    else if (a == "--buffer") cfg.frames_per_buffer = static_cast<std::uint32_t>(std::atoi(next()));
    else if (a == "--freq") freq = std::atof(next());
    else { usage(); return a == "--help" ? 0 : 2; }
  }

  auto device = lvce::audio::make_device(backend);
  if (!device) {
    const bool known = backend == "portaudio" || backend == "rtaudio" || backend == "null";
    if (known) {
      std::cerr << "backend '" << backend << "' was not compiled in. Check the CMake output line\n"
                   "'Audio backends: PortAudio=... RtAudio=...' and any warning above it, install the\n"
                   "library, set -DCMAKE_PREFIX_PATH if needed, then reset the CMake cache.\n";
    } else {
      std::cerr << "unknown backend '" << backend << "' (use portaudio, rtaudio or null)\n";
    }
    std::cerr << "available here:";
    for (const char* b : {"null", "portaudio", "rtaudio"}) {
      if (lvce::audio::make_device(b)) std::cerr << ' ' << b;
    }
    std::cerr << "\n";
    return 2;
  }

  auto devices = device->list_devices();
  if (!devices) {
    std::cerr << "[" << backend << "] device enumeration failed: " << devices.error() << "\n";
    return 1;
  }
  std::cout << "[" << backend << "] " << devices->size() << " output device(s)\n";
  for (const auto& d : *devices) {
    std::cout << "  #" << d.index << (d.is_default_output ? " *" : "  ") << d.name << " ("
              << d.host_api << ", " << d.max_output_channels << " ch, " << d.default_sample_rate
              << " Hz)\n";
  }
  if (list_only) return 0;

  lvce::audio::SineGenerator sine(cfg.sample_rate, freq, 0.2f);
  if (auto r = device->open(cfg, {&render, &sine}); !r) {
    std::cerr << "open failed: " << r.error() << "\n";
    return 1;
  }
  if (auto r = device->start(); !r) {
    std::cerr << "start failed: " << r.error() << "\n";
    return 1;
  }

  if (const auto lat = device->reported_output_latency_ms()) {
    std::cout << "reported_output_latency_ms=" << *lat << " (driver-reported, not measured)\n";
  }

  if (backend == "null") {
    auto* nd = static_cast<lvce::audio::NullDevice*>(device.get());
    const auto total = static_cast<std::uint32_t>(seconds * cfg.sample_rate);
    for (std::uint32_t done = 0; done < total; done += cfg.frames_per_buffer) {
      (void)nd->pump(cfg.frames_per_buffer);
    }
  } else {
    std::this_thread::sleep_for(std::chrono::duration<double>(seconds));
  }
  device->stop();

  const auto s = device->stats();
  std::cout << "callbacks=" << s.callbacks << " frames=" << s.frames << " xruns=" << s.xruns
            << " deadline_misses=" << s.deadline_misses << " mean_us=" << s.mean_callback_us()
            << " max_us=" << static_cast<double>(s.max_callback_ns) / 1000.0 << "\n";
  device->close();
  return 0;
}
