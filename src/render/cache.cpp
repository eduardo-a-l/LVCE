#include <lvce/render/cache.hpp>

#include <algorithm>
#include <fstream>
#include <iterator>
#include <system_error>
#include <vector>

namespace lvce::render {
namespace fs = std::filesystem;

namespace {

std::uint64_t audio_bytes(const AudioBuffer& a) { return static_cast<std::uint64_t>(a.samples.size()) * sizeof(float); }

bool write_text_atomic(const fs::path& path, const std::string& text) {
  fs::path tmp = path;
  tmp += ".tmp";
  {
    std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
    if (!out) return false;
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
    if (!out) return false;
  }
  std::error_code ec;
  fs::rename(tmp, path, ec);
  if (ec) {
    fs::remove(path, ec);
    fs::rename(tmp, path, ec);
  }
  return !ec;
}

}  // namespace

RenderCache::RenderCache(CacheConfig config) : config_(std::move(config)) {
  std::error_code ec;
  fs::create_directories(work_dir(), ec);  // also creates the cache directory itself
}

fs::path RenderCache::wav_path(const RenderKey& key) const { return config_.directory / (key.filename_stem() + ".wav"); }
fs::path RenderCache::key_path(const RenderKey& key) const { return config_.directory / (key.filename_stem() + ".key"); }

void RenderCache::remember(const std::string& canonical, const std::shared_ptr<const AudioBuffer>& audio) {
  const std::uint64_t bytes = audio_bytes(*audio);
  std::lock_guard lock(memory_mutex_);
  if (const auto it = index_.find(canonical); it != index_.end()) {
    memory_bytes_ -= it->second->bytes;
    lru_.erase(it->second);
    index_.erase(it);
  }
  if (bytes > config_.max_memory_bytes) return;  // too big to keep in memory at all
  lru_.push_front(Entry{canonical, audio, bytes});
  index_[canonical] = lru_.begin();
  memory_bytes_ += bytes;
  while (memory_bytes_ > config_.max_memory_bytes && lru_.size() > 1) {
    const Entry& oldest = lru_.back();
    memory_bytes_ -= oldest.bytes;
    index_.erase(oldest.canonical);
    lru_.pop_back();
  }
}

std::shared_ptr<const AudioBuffer> RenderCache::lookup(const RenderKey& key) {
  {
    std::lock_guard lock(memory_mutex_);
    if (const auto it = index_.find(key.canonical); it != index_.end()) {
      lru_.splice(lru_.begin(), lru_, it->second);
      auto audio = it->second->audio;
      std::lock_guard s(stats_mutex_);
      ++stats_.memory_hits;
      return audio;
    }
  }
  if (config_.max_disk_bytes > 0) {
    std::error_code ec;
    if (fs::exists(key_path(key), ec) && fs::exists(wav_path(key), ec)) {
      std::ifstream in(key_path(key), std::ios::binary);
      const std::string stored((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
      if (in.good() || in.eof()) {
        if (stored == key.canonical) {  // the whole key must match, not just the hash in the name
          if (auto decoded = read_wav_file(wav_path(key)); decoded && !decoded->truncated) {
            auto audio = std::make_shared<const AudioBuffer>(std::move(*decoded));
            fs::last_write_time(wav_path(key), fs::file_time_type::clock::now(), ec);  // recently used
            remember(key.canonical, audio);
            std::lock_guard s(stats_mutex_);
            ++stats_.disk_hits;
            return audio;
          }
        }
      }
    }
  }
  std::lock_guard s(stats_mutex_);
  ++stats_.misses;
  return nullptr;
}

std::shared_ptr<const AudioBuffer> RenderCache::store(const RenderKey& key, AudioBuffer audio) {
  auto shared = std::make_shared<const AudioBuffer>(std::move(audio));
  remember(key.canonical, shared);
  {
    std::lock_guard s(stats_mutex_);
    ++stats_.stores;
  }
  if (config_.max_disk_bytes == 0) return shared;
  {
    std::lock_guard lock(disk_mutex_);
    // The audio first, then the key: an entry only counts once both exist.
    const bool ok = write_wav_file(wav_path(key), *shared, WavSampleFormat::Float32).has_value() && write_text_atomic(key_path(key), key.canonical);
    if (!ok) {
      std::error_code ec;
      fs::remove(wav_path(key), ec);
      fs::remove(key_path(key), ec);
      std::lock_guard s(stats_mutex_);
      ++stats_.disk_errors;
    }
    enforce_disk_limit();
  }
  return shared;
}

void RenderCache::enforce_disk_limit() {
  struct File {
    fs::path wav;
    std::uint64_t size;
    fs::file_time_type time;
  };
  std::vector<File> files;
  std::uint64_t total = 0;
  std::error_code ec;
  for (fs::directory_iterator it(config_.directory, ec), end; !ec && it != end; it.increment(ec)) {
    if (it->path().extension() != ".wav") continue;
    std::error_code e2;
    const auto size = fs::file_size(it->path(), e2);
    const auto time = fs::last_write_time(it->path(), e2);
    if (e2) continue;
    files.push_back({it->path(), size, time});
    total += size;
  }
  if (total <= config_.max_disk_bytes) return;
  std::sort(files.begin(), files.end(), [](const File& a, const File& b) { return a.time < b.time; });  // oldest first
  for (const auto& f : files) {
    if (total <= config_.max_disk_bytes) break;
    std::error_code e2;
    fs::remove(f.wav, e2);
    fs::path key = f.wav;
    key.replace_extension(".key");
    fs::remove(key, e2);
    total -= std::min(total, f.size);
    std::lock_guard s(stats_mutex_);
    ++stats_.disk_evictions;
  }
}

void RenderCache::clear() {
  {
    std::lock_guard lock(memory_mutex_);
    lru_.clear();
    index_.clear();
    memory_bytes_ = 0;
  }
  std::lock_guard lock(disk_mutex_);
  std::error_code ec;
  std::vector<fs::path> doomed;
  for (fs::directory_iterator it(config_.directory, ec), end; !ec && it != end; it.increment(ec)) {
    const auto ext = it->path().extension();
    if (ext == ".wav" || ext == ".key" || ext == ".tmp") doomed.push_back(it->path());
  }
  for (const auto& p : doomed) fs::remove(p, ec);
  for (fs::directory_iterator it(work_dir(), ec), end; !ec && it != end; it.increment(ec)) doomed.push_back(it->path());
  for (const auto& p : doomed) fs::remove(p, ec);
}

CacheStats RenderCache::stats() const {
  std::lock_guard s(stats_mutex_);
  return stats_;
}

std::uint64_t RenderCache::disk_bytes() const {
  std::uint64_t total = 0;
  std::error_code ec;
  for (fs::directory_iterator it(config_.directory, ec), end; !ec && it != end; it.increment(ec)) {
    if (it->path().extension() != ".wav") continue;
    std::error_code e2;
    const auto size = fs::file_size(it->path(), e2);
    if (!e2) total += size;
  }
  return total;
}

}  // namespace lvce::render
