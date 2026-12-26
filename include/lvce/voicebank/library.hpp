#pragma once
// A folder of voicebank folders, looked up by name and loaded when first asked for.
#include <expected>
#include <filesystem>
#include <map>
#include <memory>
#include <string>

#include <lvce/voicebank/loader.hpp>

namespace lvce::voicebank {

class Library {
 public:
  explicit Library(std::filesystem::path folder) : folder_(std::move(folder)) {}

  // The bank in the subfolder `name` (UTF-8; an exact match wins, then one ignoring ASCII case).
  // `name` is a folder name, never a path. The error lists the folders there are. The pointer
  // stays valid as long as the library does. Not thread-safe.
  [[nodiscard]] std::expected<const Voicebank*, std::string> get(const std::string& name);

 private:
  std::filesystem::path folder_;
  std::map<std::string, std::unique_ptr<Voicebank>> loaded_;
};

}  // namespace lvce::voicebank
