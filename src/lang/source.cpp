#include <lvce/lang/source.hpp>

#include <algorithm>

namespace lvce::lang {

LineIndex::LineIndex(std::string_view source) : source_(source) {
  line_starts_.push_back(0);
  for (std::size_t i = 0; i < source_.size(); ++i) {
    const char c = source_[i];
    if (c == '\n' || (c == '\r' && !(i + 1 < source_.size() && source_[i + 1] == '\n'))) {
      line_starts_.push_back(static_cast<std::uint32_t>(i + 1));
    }
  }
}

std::uint32_t LineIndex::line_count() const noexcept {
  return static_cast<std::uint32_t>(line_starts_.size());
}

LineColumn LineIndex::locate(std::uint32_t offset) const {
  const auto clamped = static_cast<std::uint32_t>(std::min<std::size_t>(offset, source_.size()));
  const auto it = std::upper_bound(line_starts_.begin(), line_starts_.end(), clamped);
  const auto line_index = static_cast<std::size_t>(it - line_starts_.begin()) - 1;
  std::uint32_t column = 1;
  for (std::size_t i = line_starts_[line_index]; i < clamped; ++i) {
    if ((static_cast<unsigned char>(source_[i]) & 0xC0U) != 0x80U) ++column;  // not a continuation byte
  }
  return {static_cast<std::uint32_t>(line_index + 1), column};
}

core::SourceLocation to_source_location(const Span& span, std::string file) {
  return core::SourceLocation{std::move(file), span.line, span.column};
}

}  // namespace lvce::lang
