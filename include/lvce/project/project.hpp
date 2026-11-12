#pragma once
// Project and interoperability layer (native format, USTX, MIDI, WAV)
#include <string_view>

namespace lvce::project {

[[nodiscard]] std::string_view module_name() noexcept;

}  // namespace lvce::project
