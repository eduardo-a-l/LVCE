#pragma once
// prefix.map: per-pitch prefix/suffix applied around a lyric to form the oto alias
// ("alias = prefix + lyric + suffix"), the usual way UTAU banks split pitch ranges.
//
// File format (decoded to UTF-8 first): one entry per line, TAB-separated
//     <note name> <TAB> <prefix> <TAB> <suffix>
// e.g. "C4<TAB><TAB>_high". Prefix and suffix may be empty and are kept exactly as written.
//
// STATUS: layout and fall-back behavior follow the documented UTAU/OpenUtau conventions but are
// verified only against synthetic fixtures (the Teto bank has no prefix.map). Check against real
// banks before claiming compatibility.
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include <lvce/voicebank/diagnostic.hpp>

namespace lvce::voicebank {

struct PrefixMapEntry {
  std::string prefix;
  std::string suffix;
  bool operator==(const PrefixMapEntry&) const = default;
};

class PrefixMap {
 public:
  // Replaces any existing entry for the note.
  void set(int midi_note, PrefixMapEntry entry) { entries_[midi_note] = std::move(entry); }
  [[nodiscard]] const PrefixMapEntry* find(int midi_note) const noexcept {
    const auto it = entries_.find(midi_note);
    return it == entries_.end() ? nullptr : &it->second;
  }
  // prefix + lyric + suffix; the lyric unchanged when the note has no entry.
  [[nodiscard]] std::string apply(int midi_note, std::string_view lyric) const;
  [[nodiscard]] bool empty() const noexcept { return entries_.empty(); }
  [[nodiscard]] std::size_t size() const noexcept { return entries_.size(); }
  [[nodiscard]] const std::map<int, PrefixMapEntry>& entries() const noexcept { return entries_; }

 private:
  std::map<int, PrefixMapEntry> entries_;
};

struct PrefixMapParseResult {
  PrefixMap map;
  std::vector<Diagnostic> diagnostics;  // file is left empty; the loader fills it in
};

// Never fails: bad lines become diagnostics and are skipped. A repeated note keeps the LAST entry
// (with a warning). Lines starting with '#' or ';' and blank lines are ignored.
[[nodiscard]] PrefixMapParseResult parse_prefix_map(std::string_view utf8_text);

}  // namespace lvce::voicebank
