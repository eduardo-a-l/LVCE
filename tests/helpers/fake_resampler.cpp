// Fake UTAU-style resampler: 13 positional arguments, no mode switch. Writes a deterministic
// 44.1 kHz mono sine at the requested pitch and length. Behavior switches via the flags
// argument: "fail" -> exit 3, "hang" -> sleep a minute, "nowrite" -> exit 0 without output,
// "badwav" -> write garbage, "silent" -> all-zero audio, "short" -> half the requested length,
// "octave" -> one octave too high, "asciionly" -> fail (exit 5) if an input/output path has
// non-ASCII bytes (like moresampler), "stdouterr" -> report failure on STDOUT, exit 4.
// Every invocation also records its raw arguments to "<output>.args.txt", one per line.
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <thread>

#include "wav_io.hpp"

int main(int argc, char** argv) {
  if (argc != 14) {
    std::cerr << "expected 13 arguments, got " << (argc - 1) << "\n";
    return 64;
  }
  const std::filesystem::path in = argv[1], out = argv[2];
  const std::string note = argv[3], flags = argv[5];
  const double length_ms = std::atof(argv[7]);
  const double volume = std::atof(argv[10]);

  // Like straycat-rs, which panics on an empty pitch curve (verified on a real run): with
  // LVCE_FAKE_REQUIRE_PITCH set, fewer than two pitch points is a crash-style failure.
  if (std::getenv("LVCE_FAKE_REQUIRE_PITCH") != nullptr && std::string(argv[13]).size() < 4) {
    std::cerr << "thread 'main' panicked at src\\interpolator\\interp.rs:30:50:\ncapacity overflow\n";
    return 101;
  }

  {
    std::ofstream log(out.string() + ".args.txt", std::ios::binary | std::ios::trunc);
    for (int i = 1; i < argc; ++i) log << argv[i] << '\n';
  }
  if (flags.find("asciionly") != std::string::npos) {
    for (int a = 1; a <= 2; ++a) {
      for (const char* c = argv[a]; *c; ++c) {
        if (static_cast<unsigned char>(*c) >= 0x80) {
          std::cerr << "audioread failed\n";
          return 5;
        }
      }
    }
  }
  if (flags.find("stdouterr") != std::string::npos) {
    std::cout << "starting up\noops on stdout\n";
    return 4;
  }
  if (flags.find("hang") != std::string::npos) std::this_thread::sleep_for(std::chrono::seconds(60));
  if (flags.find("fail") != std::string::npos) {
    std::cerr << "forced failure\n";
    return 3;
  }
  if (!std::filesystem::exists(in)) {
    std::cerr << "missing input: " << in.string() << "\n";
    return 2;
  }
  if (flags.find("nowrite") != std::string::npos) return 0;
  if (flags.find("badwav") != std::string::npos) {
    std::ofstream(out, std::ios::binary) << "this is not a wav file";
    return 0;
  }

  // Note name -> MIDI -> frequency (A4 = 440 Hz).
  static const int base[7] = {9, 11, 0, 2, 4, 5, 7};  // A B C D E F G
  int semitone = base[note[0] - 'A'];
  std::size_t i = 1;
  if (note[i] == '#') {
    ++semitone;
    ++i;
  }
  const int octave = std::atoi(note.c_str() + i);
  const int midi = (octave + 1) * 12 + semitone;
  double freq = 440.0 * std::pow(2.0, (midi - 69) / 12.0);
  if (flags.find("octave") != std::string::npos) freq *= 2.0;

  lvce::testing::Wav w;
  const double effective_ms = flags.find("short") != std::string::npos ? length_ms / 2.0 : length_ms;
  const auto frames = static_cast<std::size_t>(std::llround(effective_ms * w.sample_rate / 1000.0));
  w.samples.resize(frames);
  const double amp = flags.find("silent") != std::string::npos ? 0.0 : 0.5 * (volume / 100.0) * 32767.0;
  for (std::size_t n = 0; n < frames; ++n) {
    w.samples[n] = static_cast<std::int16_t>(
        std::lround(amp * std::sin(2.0 * 3.14159265358979323846 * freq * static_cast<double>(n) / w.sample_rate)));
  }
  return lvce::testing::write_wav(out, w) ? 0 : 4;
}
