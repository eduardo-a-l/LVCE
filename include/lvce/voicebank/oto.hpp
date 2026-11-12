#pragma once
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include <lvce/voicebank/diagnostic.hpp>

namespace lvce::voicebank {

// One line of an oto.ini: `wav=alias,offset,consonant,cutoff,preutterance,overlap`.
// Values are stored exactly as written (milliseconds). Negative cutoff means "measured from the end
// of the sample" in UTAU; that interpretation is left to the consumer, nothing is normalized here.
struct OtoEntry {
  std::string wav_file;  // as written, UTF-8 (may contain '\' separators)
  std::string alias;     // if empty in the file, the wav name without extension
  double offset = 0;
  double consonant = 0;
  double cutoff = 0;
  double preutterance = 0;
  double overlap = 0;
  std::uint32_t line = 0;
};

struct OtoParseResult {
  std::vector<OtoEntry> entries;
  std::vector<Diagnostic> diagnostics;
};

// Parses already-decoded (UTF-8) oto.ini text. Malformed lines are skipped with a diagnostic.
[[nodiscard]] OtoParseResult parse_oto(std::string_view utf8_text);

}  // namespace lvce::voicebank
