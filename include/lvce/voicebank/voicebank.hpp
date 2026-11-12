#pragma once
// Voicebank layer (oto.ini, character.txt, prefix.map, encodings)
#include <string_view>

namespace lvce::voicebank {

[[nodiscard]] std::string_view module_name() noexcept;

}  // namespace lvce::voicebank
