#pragma once
// Text decoding for voicebank files. Voicebank text files are frequently CP932 (Shift-JIS),
// not UTF-8, so decoding is explicit, strict and never silently lossy.
#include <cstddef>
#include <expected>
#include <string>
#include <string_view>

namespace lvce::voicebank {

enum class TextEncoding { Utf8, Cp932 };

// Strictly decodes to UTF-8. Fails (instead of substituting U+FFFD) on invalid input, so a wrong
// encoding choice is reported rather than hidden. A leading UTF-8 BOM is removed.
[[nodiscard]] std::expected<std::string, std::string> decode_to_utf8(std::string_view bytes,
                                                                     TextEncoding encoding);

// Heuristic only: BOM or valid UTF-8 => Utf8, otherwise Cp932. Legacy text can occasionally be
// valid in both; callers should allow the user to override the result.
[[nodiscard]] TextEncoding detect_text_encoding(std::string_view bytes) noexcept;

// Converts '\' to '/'. Voicebank metadata often contains Windows-style relative paths.
[[nodiscard]] std::string normalize_path_separators(std::string_view path);

}  // namespace lvce::voicebank
