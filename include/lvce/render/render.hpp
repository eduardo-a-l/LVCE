#pragma once
// Rendering layer (backends, queues, cache, partial re-rendering)
#include <string_view>

namespace lvce::render {

[[nodiscard]] std::string_view module_name() noexcept;

}  // namespace lvce::render
