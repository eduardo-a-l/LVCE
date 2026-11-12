#pragma once
#include <cstddef>
#include <expected>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include <lvce/voicebank/character.hpp>
#include <lvce/voicebank/diagnostic.hpp>
#include <lvce/voicebank/oto.hpp>
#include <lvce/voicebank/text.hpp>

namespace lvce::voicebank {

struct ResolvedEntry {
  OtoEntry oto;
  std::filesystem::path sample_path;
  bool sample_exists = false;
};

// One oto.ini and the sub-bank directory it lives in.
struct OtoFile {
  std::filesystem::path directory;
  TextEncoding encoding = TextEncoding::Utf8;
  std::vector<ResolvedEntry> entries;
};

struct AliasRef {
  std::size_t file = 0;
  std::size_t entry = 0;
};

struct LoadOptions {
  std::optional<TextEncoding> encoding;  // if unset, detected per file
};

class Voicebank {
 public:
  std::filesystem::path root;
  CharacterInfo character;
  std::vector<OtoFile> oto_files;
  std::vector<Diagnostic> diagnostics;

  // Exact, byte-wise alias lookup. No Unicode normalization is applied: full-width and half-width
  // forms are different aliases. Several entries may share one alias (different sub-banks).
  [[nodiscard]] const std::vector<AliasRef>& lookup(std::string_view alias) const;
  [[nodiscard]] const ResolvedEntry& at(AliasRef ref) const { return oto_files[ref.file].entries[ref.entry]; }
  [[nodiscard]] std::size_t entry_count() const noexcept;

 private:
  friend std::expected<Voicebank, std::string> load_voicebank(const std::filesystem::path&,
                                                              const LoadOptions&);
  std::unordered_map<std::string, std::vector<AliasRef>> index_;
};

// Recursively discovers every oto.ini under `root`, decodes and parses it, resolves sample files and
// reads character.txt if present. Problems become diagnostics; only an unreadable root is an error.
[[nodiscard]] std::expected<Voicebank, std::string> load_voicebank(
    const std::filesystem::path& root, const LoadOptions& options = {});

}  // namespace lvce::voicebank
