#pragma once
// Safe installation of a singer archive into a new directory (spec 3.2, 11.3, 20.3).
//
// Policy:
//  * The whole archive is validated BEFORE anything is written (plan_install). Unsafe paths
//    (zip-slip), undecodable names, encrypted or unsupported entries, name conflicts and limit
//    violations refuse the entire install; there is no partial install of a suspicious archive.
//    Symbolic links are skipped with a warning and never created.
//  * Files are extracted into a sibling temporary directory and moved into place only after every
//    file has been written and its CRC-32 verified. Any failure or cancellation removes the
//    temporary directory, so no half-installed singer is ever left behind.
//  * An existing non-empty destination is refused; there is deliberately no overwrite option.
//  * Voicebanks are never bundled or redistributed by LVCE; this installs a user's own archive.
#include <cstdint>
#include <expected>
#include <filesystem>
#include <functional>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

#include <lvce/voicebank/zip.hpp>

namespace lvce::voicebank {

struct InstallProgress {
  std::size_t files_done = 0;
  std::size_t files_total = 0;
  std::uint64_t bytes_done = 0;
  std::uint64_t bytes_total = 0;
  std::string_view current;  // relative path of the file just written
};

struct InstallOptions {
  std::uint64_t max_total_size = 4ULL << 30;  // declared uncompressed bytes, whole archive
  std::uint64_t max_file_size = 1ULL << 30;   // declared uncompressed bytes, one file
  std::size_t max_entries = 20000;
  bool strip_common_root = true;  // install the contents of a single top-level folder directly
  std::function<void(const InstallProgress&)> on_progress;
};

struct InstallError {
  enum class Kind {
    InvalidDestination,  // missing name, exists and is not empty, cannot be created
    UnsafeEntries,       // zip-slip, undecodable names, device names, ...
    UnsupportedEntries,  // encrypted or unsupported compression
    LimitExceeded,
    Conflict,            // duplicate / case-colliding names, file vs folder
    ReadFailed,          // an entry could not be decompressed or failed its CRC
    Io,                  // writing failed
    Cancelled
  };
  Kind kind = Kind::Io;
  std::string message;
  std::vector<std::string> details;  // one line per offending entry where applicable
};

struct PlannedEntry {
  std::size_t index = 0;      // into ZipArchive::entries()
  std::string relative_path;  // UTF-8, '/'-separated, root already stripped, normalized
  bool is_directory = false;
};

struct InstallPlan {
  std::vector<PlannedEntry> entries;  // directories first-come order, files in archive order
  std::size_t file_count = 0;
  std::uint64_t total_size = 0;
  std::string stripped_root;          // empty if nothing was stripped
  std::vector<std::string> warnings;  // e.g. skipped symbolic links
};

// Validates the archive against the policy above. Touches nothing on disk.
[[nodiscard]] std::expected<InstallPlan, InstallError> plan_install(const ZipArchive& archive,
                                                                    const InstallOptions& options = {});

struct InstallResult {
  std::filesystem::path installed_root;
  std::size_t files_written = 0;
  std::uint64_t bytes_written = 0;
  std::vector<std::string> warnings;
};

// Installs into `destination`, which must not exist or must be an empty directory.
[[nodiscard]] std::expected<InstallResult, InstallError> install_zip(const ZipArchive& archive,
                                                                     const std::filesystem::path& destination,
                                                                     const InstallOptions& options = {},
                                                                     std::stop_token stop = {});

// A reasonable singer folder name: the archive's common root folder, else `archive_stem`;
// cleaned so it is a single safe path component ("singer" if nothing usable remains).
[[nodiscard]] std::string suggested_folder_name(const ZipPreview& preview, std::string_view archive_stem);

}  // namespace lvce::voicebank
