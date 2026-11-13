#include <lvce/voicebank/prefix_map.hpp>

#include <lvce/core/note_name.hpp>

namespace lvce::voicebank {

std::string PrefixMap::apply(int midi_note, std::string_view lyric) const {
  const auto* e = find(midi_note);
  if (!e) return std::string(lyric);
  std::string out;
  out.reserve(e->prefix.size() + lyric.size() + e->suffix.size());
  out += e->prefix;
  out += lyric;
  out += e->suffix;
  return out;
}

PrefixMapParseResult parse_prefix_map(std::string_view text) {
  PrefixMapParseResult result;
  const auto warn = [&](std::uint32_t line, std::string msg) {
    result.diagnostics.push_back({Diagnostic::Severity::Warning, {}, line, std::move(msg)});
  };

  std::size_t pos = 0;
  std::uint32_t line_no = 0;
  while (pos <= text.size()) {
    const auto nl = text.find('\n', pos);
    std::string_view line = text.substr(pos, nl == std::string_view::npos ? std::string_view::npos : nl - pos);
    pos = nl == std::string_view::npos ? text.size() + 1 : nl + 1;
    ++line_no;
    if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
    if (line.empty()) continue;
    if (line.front() == '#' || line.front() == ';') continue;

    // Split on TAB into at most three fields; anything beyond the third is reported.
    std::vector<std::string_view> fields;
    std::size_t start = 0;
    for (;;) {
      const auto tab = line.find('\t', start);
      if (tab == std::string_view::npos) {
        fields.push_back(line.substr(start));
        break;
      }
      fields.push_back(line.substr(start, tab - start));
      start = tab + 1;
    }

    const auto midi = core::parse_note_name(fields[0]);
    if (!midi) {
      warn(line_no, "unrecognized note name '" + std::string(fields[0]) +
                        "' (expected e.g. C4 or C#4, tab-separated from prefix and suffix); line skipped");
      continue;
    }
    if (fields.size() > 3) {
      warn(line_no, "more than three tab-separated fields; extra fields ignored");
    }
    PrefixMapEntry entry;
    if (fields.size() > 1) entry.prefix = std::string(fields[1]);
    if (fields.size() > 2) entry.suffix = std::string(fields[2]);
    if (result.map.find(*midi) != nullptr) {
      warn(line_no, "note " + std::string(fields[0]) + " appears more than once; the last entry wins");
    }
    result.map.set(*midi, std::move(entry));
  }
  return result;
}

}  // namespace lvce::voicebank
