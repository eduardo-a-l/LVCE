#include <lvce/voicebank/oto.hpp>

#include <charconv>
#include <system_error>

namespace lvce::voicebank {
namespace {

std::string_view trim(std::string_view s) noexcept {
  while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.remove_prefix(1);
  while (!s.empty() && (s.back() == ' ' || s.back() == '\t')) s.remove_suffix(1);
  return s;
}

// Empty field => 0 (as UTAU does). Returns false if the field is non-empty and not a number.
bool parse_number(std::string_view field, double& out) noexcept {
  field = trim(field);
  if (field.empty()) {
    out = 0;
    return true;
  }
  const char* first = field.data();
  const char* last = first + field.size();
  const auto [ptr, ec] = std::from_chars(first, last, out);
  return ec == std::errc{} && ptr == last;
}

std::string stem_of(std::string_view wav) {
  const auto dot = wav.rfind('.');
  const auto sep = wav.find_last_of("/\\");
  if (dot == std::string_view::npos || (sep != std::string_view::npos && dot < sep)) {
    return std::string(wav);
  }
  return std::string(wav.substr(0, dot));
}

}  // namespace

OtoParseResult parse_oto(std::string_view text) {
  OtoParseResult result;
  std::uint32_t line_no = 0;
  std::size_t pos = 0;
  while (pos <= text.size()) {
    const auto nl = text.find('\n', pos);
    std::string_view line =
        text.substr(pos, nl == std::string_view::npos ? std::string_view::npos : nl - pos);
    pos = nl == std::string_view::npos ? text.size() + 1 : nl + 1;
    ++line_no;
    if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
    if (trim(line).empty()) continue;

    auto error = [&](std::string msg) {
      result.diagnostics.push_back({Diagnostic::Severity::Error, {}, line_no, std::move(msg)});
    };
    auto warn = [&](std::string msg) {
      result.diagnostics.push_back({Diagnostic::Severity::Warning, {}, line_no, std::move(msg)});
    };

    const auto eq = line.find('=');
    if (eq == std::string_view::npos) {
      error("missing '=' between sample file and parameters");
      continue;
    }
    OtoEntry e;
    e.line = line_no;
    e.wav_file = std::string(line.substr(0, eq));
    if (e.wav_file.empty()) {
      error("empty sample file name");
      continue;
    }

    // Split the parameters on ','. The alias is the first field; it may itself be empty.
    std::vector<std::string_view> fields;
    std::string_view rest = line.substr(eq + 1);
    for (;;) {
      const auto comma = rest.find(',');
      fields.push_back(rest.substr(0, comma));
      if (comma == std::string_view::npos) break;
      rest.remove_prefix(comma + 1);
    }
    if (fields.size() < 6) warn("expected 6 fields, found " + std::to_string(fields.size()) + "; missing values read as 0");
    if (fields.size() > 6) warn("expected 6 fields, found " + std::to_string(fields.size()) + "; extra values ignored");

    e.alias = std::string(fields[0]);
    if (e.alias.empty()) e.alias = stem_of(e.wav_file);

    double* targets[5] = {&e.offset, &e.consonant, &e.cutoff, &e.preutterance, &e.overlap};
    bool ok = true;
    for (std::size_t i = 0; i < 5; ++i) {
      if (i + 1 >= fields.size()) break;
      if (!parse_number(fields[i + 1], *targets[i])) {
        error("field " + std::to_string(i + 2) + " is not a number: '" +
              std::string(trim(fields[i + 1])) + "'");
        ok = false;
        break;
      }
    }
    if (ok) result.entries.push_back(std::move(e));
  }
  return result;
}

}  // namespace lvce::voicebank
