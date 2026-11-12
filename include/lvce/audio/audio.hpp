#pragma once
// Audio engine (device abstraction, mixer, transport; real-time safe)
#include <string_view>

namespace lvce::audio {

[[nodiscard]] std::string_view module_name() noexcept;

}  // namespace lvce::audio
