#pragma once
// Export to OpenUtau's project format (USTX, YAML), written as version 0.6, which newer OpenUtau
// upgrades on opening.
#include <string>
#include <vector>

#include <lvce/core/model.hpp>

namespace lvce::app {

struct UstxOptions {
  std::string name = "LVCE song";
  std::string singer;  // for tracks without voice(); OpenUtau shows it until a singer is picked
};

struct Ustx {
  std::string text;                   // the file, UTF-8
  std::vector<std::string> warnings;  // what could not be carried over exactly
};

// Notes keep pitch, timing, glides, vibrato, velocity, volume and the flags g, B, H and P. Romaji
// becomes kana and a lyric of several morae becomes one note per mora, as LVCE sings it.
[[nodiscard]] Ustx to_ustx(const core::Project& project, const UstxOptions& options = {});

}  // namespace lvce::app
