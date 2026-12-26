#pragma once
// What the editor offers to complete at a place in a song's source.
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace lvce::app {

struct Completion {
  std::string prefix;              // the word typed so far; it ends at the cursor
  bool annotation = false;         // the word follows '@'
  std::vector<std::string> words;  // whole words that start with the prefix, sorted
};

// `cursor` is a byte offset into the UTF-8 `source`. Offers annotation names after '@', otherwise
// keywords and the names already used in the source. Nothing inside a comment or a string.
[[nodiscard]] Completion complete(std::string_view source, std::size_t cursor);

}  // namespace lvce::app
