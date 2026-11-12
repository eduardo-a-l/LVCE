#pragma once
// Musical Core (project model, timing, identity, provenance, overrides)
#include <string_view>

namespace lvce::core {

[[nodiscard]] std::string_view module_name() noexcept;

}  // namespace lvce::core
