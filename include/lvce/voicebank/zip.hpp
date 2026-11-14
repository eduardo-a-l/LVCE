#pragma once
// Read-only ZIP access for installing singer archives (spec 11.3: archive filename encoding is a
// separate concern from text-file encoding and from filesystem paths).
//
// Supported: stored and deflate entries, UTF-8 flag, Info-ZIP Unicode Path extra field, legacy
// CP932 / UTF-8 names with detection and override. NOT supported (reported as errors): ZIP64,
// multi-disk archives, encryption, other compression methods.
//
// The archive is untrusted input. Opening never extracts anything; reading is bounded by an
// explicit size limit and verified against the stored CRC-32.
#include <cstdint>
#include <expected>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace lvce::voicebank {

enum class NameEncoding { Auto, Utf8, Cp932 };

enum class NameSource {
  Ascii,              // pure ASCII: encoding is irrelevant
  UnicodeExtraField,  // Info-ZIP 0x7075 field, validated against the stored name
  Utf8Flag,           // general-purpose bit 11
  DetectedUtf8,       // legacy bytes that are valid UTF-8 (Auto)
  DetectedCp932,      // legacy bytes decoded as CP932 (Auto)
  ForcedUtf8,         // caller override
  ForcedCp932,        // caller override
  Undecodable         // could not be decoded; `name` is %XX-escaped and must not be extracted
};

struct ZipEntry {
  std::string raw_name;  // exactly the bytes stored in the archive
  std::string name;      // decoded UTF-8 with '/' separators ('\\' converted)
  NameSource name_source = NameSource::Ascii;
  bool name_ok = true;   // false iff name_source == Undecodable
  bool had_backslashes = false;
  bool is_directory = false;
  bool is_symlink = false;
  bool encrypted = false;
  std::uint16_t method = 0;  // 0 stored, 8 deflate
  std::uint32_t crc32 = 0;
  std::uint64_t compressed_size = 0;
  std::uint64_t size = 0;
  std::uint64_t local_offset = 0;
};

struct ZipOpenOptions {
  NameEncoding names = NameEncoding::Auto;  // applies to names without Unicode information
};

// Both plausible decodings of a legacy name, for showing the user a choice.
struct NameCandidates {
  std::optional<std::string> utf8;
  std::optional<std::string> cp932;
};
[[nodiscard]] NameCandidates name_candidates(std::string_view raw_name);

class ZipArchive {
 public:
  [[nodiscard]] static std::expected<ZipArchive, std::string> open(const std::filesystem::path& path,
                                                                   const ZipOpenOptions& options = {});
  [[nodiscard]] static std::expected<ZipArchive, std::string> open_memory(std::string bytes,
                                                                          const ZipOpenOptions& options = {});

  [[nodiscard]] const std::vector<ZipEntry>& entries() const noexcept { return entries_; }
  // The encoding Auto settled on for legacy names (Utf8 if no legacy name needed one).
  [[nodiscard]] NameEncoding legacy_encoding() const noexcept { return legacy_encoding_; }
  // True when some legacy name decodes successfully under both encodings to different text, so the
  // choice cannot be made reliably and the user should confirm it from a preview.
  [[nodiscard]] bool names_ambiguous() const noexcept { return ambiguous_; }
  [[nodiscard]] const std::vector<std::string>& warnings() const noexcept { return warnings_; }

  // Decompresses one entry. Fails if it is encrypted, unsupported, larger than `max_size`, its
  // local header disagrees with the central directory, or the CRC-32 does not match.
  // Not safe to call concurrently on the same archive.
  [[nodiscard]] std::expected<std::string, std::string> read(std::size_t index,
                                                             std::uint64_t max_size = 1ULL << 30) const;

  struct Source;  // implementation detail

 private:
  std::shared_ptr<Source> source_;
  std::vector<ZipEntry> entries_;
  NameEncoding legacy_encoding_ = NameEncoding::Utf8;
  bool ambiguous_ = false;
  std::vector<std::string> warnings_;
  friend struct ZipAccess;
};

// Why an entry name must not be extracted as-is (empty if it is safe). Works on the decoded,
// '/'-separated name. Rejects absolute paths, "..", drive letters and ':' (NTFS streams),
// control characters, trailing dot/space, Windows device names and over-long components.
[[nodiscard]] std::optional<std::string> unsafe_path_reason(std::string_view name);

struct UnsafeEntry {
  std::size_t index = 0;
  std::string reason;
};

struct ZipPreview {
  std::size_t file_count = 0;
  std::size_t directory_count = 0;
  std::uint64_t total_size = 0;        // declared uncompressed bytes (saturating)
  std::uint64_t total_compressed = 0;
  std::vector<std::string> oto_ini_paths;
  std::optional<std::string> character_txt;
  std::optional<std::string> prefix_map;
  std::size_t wav_count = 0;
  std::size_t frq_count = 0;
  std::string common_root;  // single top-level folder shared by every entry, else empty
  bool looks_like_voicebank = false;  // at least one oto.ini
  std::vector<UnsafeEntry> unsafe_entries;
  std::vector<std::string> warnings;
};

// Inspects the archive without extracting anything.
[[nodiscard]] ZipPreview make_preview(const ZipArchive& archive);

}  // namespace lvce::voicebank
