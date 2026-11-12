#pragma once
#include <cstdint>
#include <string>

namespace lvce::voicebank {

struct Diagnostic {
  enum class Severity { Warning, Error };
  Severity severity = Severity::Warning;
  std::string file;        // UTF-8 path or empty
  std::uint32_t line = 0;  // 1-based, 0 if not applicable
  std::string message;
};

}  // namespace lvce::voicebank
