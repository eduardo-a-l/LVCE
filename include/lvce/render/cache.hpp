#pragma once
// Cache of rendered segments (spec 6.4): a memory LRU in front of a directory on disk, keyed by
// RenderKey. It is an optimization only: it can be deleted at any time and rebuilt, and a corrupt or
// foreign entry is simply a miss.
//
// Safety: every hit compares the full canonical key text (stored beside the audio), not just the
// 64-bit hash in the file name, so a hash collision can never return the wrong audio. Files are
// written to a temporary name and renamed, so a reader never sees a half-written entry. Audio is
// stored as 32-bit float, which holds the decoded samples of 16- and 24-bit resampler output
// exactly: a cached segment is bit-identical to a freshly rendered one.
//
// Thread-safe: lookup/store may be called from several render workers at once.
#include <cstdint>
#include <filesystem>
#include <list>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>

#include <lvce/render/audio_io.hpp>
#include <lvce/render/plan.hpp>

namespace lvce::render {

struct CacheConfig {
  std::filesystem::path directory;
  std::uint64_t max_disk_bytes = std::uint64_t{1} << 30;      // 0 disables the disk cache (memory only)
  std::uint64_t max_memory_bytes = std::uint64_t{256} << 20;  // in-memory audio, as float samples
};

struct CacheStats {
  std::uint64_t memory_hits = 0;
  std::uint64_t disk_hits = 0;
  std::uint64_t misses = 0;
  std::uint64_t stores = 0;
  std::uint64_t disk_evictions = 0;
  std::uint64_t disk_errors = 0;  // failed writes: the entry then lives in memory only
};

class RenderCache {
 public:
  explicit RenderCache(CacheConfig config);

  // The cached audio for `key`, or null.
  [[nodiscard]] std::shared_ptr<const AudioBuffer> lookup(const RenderKey& key);
  // Stores `audio` under `key` and returns the shared copy. Disk failures are counted, not fatal.
  std::shared_ptr<const AudioBuffer> store(const RenderKey& key, AudioBuffer audio);

  // A directory for the resampler's temporary output files (created by the constructor).
  [[nodiscard]] std::filesystem::path work_dir() const { return config_.directory / "work"; }

  // Deletes every entry (memory and disk) but not the directory itself.
  void clear();
  [[nodiscard]] CacheStats stats() const;
  [[nodiscard]] std::uint64_t disk_bytes() const;  // total size of the entries on disk

 private:
  struct Entry {
    std::string canonical;
    std::shared_ptr<const AudioBuffer> audio;
    std::uint64_t bytes = 0;
  };
  using Lru = std::list<Entry>;

  [[nodiscard]] std::filesystem::path wav_path(const RenderKey& key) const;
  [[nodiscard]] std::filesystem::path key_path(const RenderKey& key) const;
  void remember(const std::string& canonical, const std::shared_ptr<const AudioBuffer>& audio);  // memory LRU
  void enforce_disk_limit();

  CacheConfig config_;
  mutable std::mutex memory_mutex_;
  Lru lru_;  // front = most recently used
  std::unordered_map<std::string, Lru::iterator> index_;
  std::uint64_t memory_bytes_ = 0;
  mutable std::mutex disk_mutex_;  // serializes writes and eviction
  mutable std::mutex stats_mutex_;
  CacheStats stats_;
};

}  // namespace lvce::render
