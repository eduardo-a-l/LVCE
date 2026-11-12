#pragma once
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace lvce::voicebank {

struct CharacterInfo {
  std::string name;
  std::string image;
  std::string sample;  // as written; use normalize_path_separators() before using as a path
  std::vector<std::pair<std::string, std::string>> fields;  // every key=value line, in order
  std::vector<std::string> extra_lines;                     // free-form lines without '='
};

[[nodiscard]] CharacterInfo parse_character(std::string_view utf8_text);

}  // namespace lvce::voicebank
