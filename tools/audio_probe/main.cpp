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

std::string lower_ascii(std::string s) {
  for (char& c : s) {
    if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
  }
  return s;
}

// Case-insensitive (ASCII) substring match; an empty needle matches everything.
bool contains_ci(const std::string& haystack, const std::string& needle) {
  return needle.empty() || lower_ascii(haystack).find(lower_ascii(needle)) != std::string::npos;
}

void usage() {
  std::cout << "usage: lvce_audio_probe [--backend portaudio|rtaudio|null] [--list]\n"
               "       [--seconds N] [--device INDEX | --api TEXT [--name TEXT]]\n"
               "       [--rate HZ] [--buffer FRAMES] [--freq HZ]\n"
               "  --api/--name pick the first output device whose host API / name contains TEXT\n"
               "  (case-insensitive). Prefer them over --device: indices change when devices are\n"
               "  plugged in or removed.\n";
}

}  // namespace

int main(int argc, char** argv) {
#ifdef _WIN32
  SetConsoleOutputCP(CP_UTF8);  // device names are UTF-8; only affects real consoles
#endif
  std::string backend = "portaudio";
  bool list_only = false;
  std::string api_filter, name_filter;
  double seconds = 2.0, freq = 440.0;
  lvce::audio::StreamConfig cfg;
  for (int i = 1; i < argc; ++i) {
    const std::string a = argv[i];
    auto next = [&]() -> const char* { return i + 1 < argc ? argv[++i] : "0"; };
    if (a == "--backend") backend = next();
    else if (a == "--list") list_only = true;
    else if (a == "--seconds") seconds = std::atof(next());
    else if (a == "--device") cfg.device_index = std::atoi(next());
    else if (a == "--api") api_filter = next();
    else if (a == "--name") name_filter = next();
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

  if (cfg.device_index < 0 && (!api_filter.empty() || !name_filter.empty())) {
    for (const auto& d : *devices) {
      if (contains_ci(d.host_api, api_filter) && contains_ci(d.name, name_filter)) {
        cfg.device_index = d.index;
        std::cout << "selected #" << d.index << " " << d.name << " (" << d.host_api << ")\n";
        break;
      }
    }
    if (cfg.device_index < 0) {
      std::cerr << "no output device matches --api '" << api_filter << "' --name '" << name_filter
                << "'\n";
      return 1;
    }
  }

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
