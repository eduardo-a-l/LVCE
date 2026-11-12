#pragma once
// Language layer (lexer, parser, AST, semantics, Musical IR generation)
#include <string_view>

namespace lvce::lang {

[[nodiscard]] std::string_view module_name() noexcept;

}  // namespace lvce::lang
