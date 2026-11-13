#pragma once
// Minimal 16-bit mono PCM WAV reader/writer for test helpers. Assumes a little-endian host.
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <vector>

namespace lvce::testing {

struct Wav {
  std::uint32_t sample_rate = 44100;
  std::vector<std::int16_t> samples;
};

inline bool write_wav(const std::filesystem::path& path, const Wav& w) {
  std::ofstream f(path, std::ios::binary | std::ios::trunc);
  if (!f) return false;
  const auto data_bytes = static_cast<std::uint32_t>(w.samples.size() * 2);
  const auto put32 = [&](std::uint32_t v) { f.write(reinterpret_cast<const char*>(&v), 4); };
  const auto put16 = [&](std::uint16_t v) { f.write(reinterpret_cast<const char*>(&v), 2); };
  f.write("RIFF", 4);
  put32(36 + data_bytes);
  f.write("WAVEfmt ", 8);
  put32(16);
  put16(1);  // PCM
  put16(1);  // mono
  put32(w.sample_rate);
  put32(w.sample_rate * 2);
  put16(2);
  put16(16);
  f.write("data", 4);
  put32(data_bytes);
  f.write(reinterpret_cast<const char*>(w.samples.data()), static_cast<std::streamsize>(data_bytes));
  return static_cast<bool>(f);
}

inline std::optional<Wav> read_wav(const std::filesystem::path& path) {
  std::ifstream f(path, std::ios::binary);
  if (!f) return std::nullopt;
  char id[4];
  std::uint32_t size = 0;
  if (!f.read(id, 4) || std::memcmp(id, "RIFF", 4) != 0) return std::nullopt;
  f.read(reinterpret_cast<char*>(&size), 4);
  if (!f.read(id, 4) || std::memcmp(id, "WAVE", 4) != 0) return std::nullopt;
  Wav w;
  while (f.read(id, 4) && f.read(reinterpret_cast<char*>(&size), 4)) {
    if (std::memcmp(id, "fmt ", 4) == 0) {
      std::uint16_t fmt = 0, ch = 0, bits = 0;
      std::uint32_t rate = 0, byte_rate = 0;
      std::uint16_t align = 0;
      f.read(reinterpret_cast<char*>(&fmt), 2);
      f.read(reinterpret_cast<char*>(&ch), 2);
      f.read(reinterpret_cast<char*>(&rate), 4);
      f.read(reinterpret_cast<char*>(&byte_rate), 4);
      f.read(reinterpret_cast<char*>(&align), 2);
      f.read(reinterpret_cast<char*>(&bits), 2);
      if (fmt != 1 || ch != 1 || bits != 16) return std::nullopt;
      w.sample_rate = rate;
      f.seekg(static_cast<std::streamoff>(size) - 16, std::ios::cur);
    } else if (std::memcmp(id, "data", 4) == 0) {
      w.samples.resize(size / 2);
      f.read(reinterpret_cast<char*>(w.samples.data()), static_cast<std::streamsize>(size));
      return f ? std::optional<Wav>(std::move(w)) : std::nullopt;
    } else {
      f.seekg(static_cast<std::streamoff>(size), std::ios::cur);
    }
  }
  return std::nullopt;
}

}  // namespace lvce::testing
