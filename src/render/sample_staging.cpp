#include <lvce/render/sample_staging.hpp>

#include <array>
#include <chrono>
#include <cstdint>
#include <system_error>

namespace lvce::render {
namespace fs = std::filesystem;

namespace {

std::string utf8(const fs::path& p) {
  const auto u = p.u8string();
  return {reinterpret_cast<const char*>(u.data()), u.size()};
}

struct Fnv {
  std::uint64_t h = 1469598103934665603ULL;
  void bytes(const void* data, std::size_t n) {
    const auto* p = static_cast<const unsigned char*>(data);
    for (std::size_t i = 0; i < n; ++i) {
      h ^= p[i];
      h *= 1099511628211ULL;
    }
  }
  template <class T>
  void value(T v) { bytes(&v, sizeof v); }
};

fs::path frq_of(fs::path wav) {
  wav.replace_extension();
  wav += "_wav.frq";  // UTAU: "<name without .wav>_wav.frq" beside the sample
  return wav;
}

std::string hex16(std::uint64_t v) {
  static const char* digits = "0123456789abcdef";
  std::string s(16, '0');
  for (int i = 15; i >= 0; --i, v >>= 4) s[static_cast<std::size_t>(i)] = digits[v & 15U];
  return s;
}

}  // namespace

bool SampleStaging::is_ascii_path(const fs::path& p) {
  for (const char c : utf8(p)) {
    if (static_cast<unsigned char>(c) >= 0x80) return false;
  }
  return true;
}

std::expected<StagedSample, std::string> SampleStaging::stage(const fs::path& sample) const {
  if (!is_ascii_path(root_)) {
    return std::unexpected("the staging folder path must be ASCII-only: " + utf8(root_));
  }
  std::error_code ec;
  if (!fs::is_regular_file(sample, ec)) return std::unexpected("sample file not found: " + utf8(sample));
  const auto size = fs::file_size(sample, ec);
  if (ec) return std::unexpected("cannot read sample size: " + ec.message());
  const auto mtime = fs::last_write_time(sample, ec).time_since_epoch().count();
  if (ec) return std::unexpected("cannot read sample time: " + ec.message());

  const fs::path frq = frq_of(sample);
  std::uintmax_t frq_size = 0;
  std::int64_t frq_time = 0;
  const bool has_frq = fs::is_regular_file(frq, ec);
  if (has_frq) {
    frq_size = fs::file_size(frq, ec);
    frq_time = static_cast<std::int64_t>(fs::last_write_time(frq, ec).time_since_epoch().count());
  }

  Fnv key;
  const std::string src = utf8(fs::absolute(sample, ec));
  key.bytes(src.data(), src.size());
  key.value<std::uint64_t>(size);
  key.value<std::int64_t>(static_cast<std::int64_t>(mtime));
  key.value<std::uint64_t>(frq_size);
  key.value<std::int64_t>(frq_time);
  const fs::path dir = root_ / ("s" + hex16(key.h));
  const fs::path staged = dir / "input.wav";

  if (fs::is_regular_file(staged, ec) && fs::file_size(staged, ec) == size) return StagedSample{staged, true};

  fs::create_directories(root_, ec);
  if (ec) return std::unexpected("cannot create staging folder: " + ec.message());
  fs::path tmp;
  for (int i = 0; i < 100; ++i) {
    tmp = root_ / ("tmp" + hex16(key.h) + "_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) +
                   "_" + std::to_string(i));
    if (fs::create_directory(tmp, ec)) break;
    tmp.clear();
  }
  if (tmp.empty()) return std::unexpected("cannot create a temporary staging folder");

  const auto cleanup = [&] {
    std::error_code rm;
    fs::remove_all(tmp, rm);
  };
  fs::copy_file(sample, tmp / "input.wav", fs::copy_options::none, ec);
  if (ec) {
    cleanup();
    return std::unexpected("cannot copy the sample: " + ec.message());
  }
  if (has_frq) {
    fs::copy_file(frq, tmp / "input_wav.frq", fs::copy_options::none, ec);
    if (ec) {
      cleanup();
      return std::unexpected("cannot copy the frequency file: " + ec.message());
    }
  }
  fs::rename(tmp, dir, ec);
  if (ec) {
    cleanup();
    // Another thread or process staged the same sample first: use theirs.
    if (fs::is_regular_file(staged, ec) && fs::file_size(staged, ec) == size) return StagedSample{staged, true};
    return std::unexpected("cannot move the staged sample into place");
  }
  return StagedSample{staged, false};
}

}  // namespace lvce::render
