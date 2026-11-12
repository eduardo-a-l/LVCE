#pragma once
// Phonemization layer
#include <string_view>

namespace lvce::phonemizer {

[[nodiscard]] std::string_view module_name() noexcept;

}  // namespace lvce::phonemizer
