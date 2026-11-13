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
#include <lvce/voicebank/prefix_map.hpp>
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

// Result of turning (note, lyric) into oto entries through the bank's prefix.map.
struct AliasResolution {
  std::string alias;                            // the alias that produced refs (or the plain lyric)
  const std::vector<AliasRef>* refs = nullptr;  // matching entries; empty if none (never null)
  bool mapped = false;       // a prefix/suffix was applied and its alias was found
  bool fell_back = false;    // the mapped alias was missing, so the plain lyric was used
};

class Voicebank {
 public:
  std::filesystem::path root;
  CharacterInfo character;
  PrefixMap prefix_map;  // empty if the bank has no prefix.map
  std::vector<OtoFile> oto_files;
  std::vector<Diagnostic> diagnostics;

  // Exact, byte-wise alias lookup. No Unicode normalization is applied: full-width and half-width
  // forms are different aliases. Several entries may share one alias (different sub-banks).
  [[nodiscard]] const std::vector<AliasRef>& lookup(std::string_view alias) const;
  // Looks up prefix + lyric + suffix for the note's pitch. If that alias does not exist, falls
  // back to the plain lyric and says so (fell_back), so callers can report it rather than hide it.
  [[nodiscard]] AliasResolution resolve(int midi_note, std::string_view lyric) const;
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
