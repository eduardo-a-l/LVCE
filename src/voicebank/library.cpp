#include <lvce/voicebank/library.hpp>

#include <algorithm>
#include <system_error>
#include <vector>

namespace lvce::voicebank {
namespace fs = std::filesystem;
namespace {

std::string utf8(const fs::path& p) {
  const auto u = p.u8string();
  return std::string(u.begin(), u.end());
}

std::string folded(std::string s) {
  for (char& c : s) {
    if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
  }
  return s;
}

}  // namespace

std::expected<const Voicebank*, std::string> Library::get(const std::string& name) {
  if (const auto it = loaded_.find(name); it != loaded_.end()) return it->second.get();

  std::vector<std::pair<std::string, fs::path>> folders;
  std::error_code ec;
  for (fs::directory_iterator it(folder_, ec), end; !ec && it != end; it.increment(ec)) {
    std::error_code type;
    if (it->is_directory(type)) folders.emplace_back(utf8(it->path().filename()), it->path());
  }
  std::sort(folders.begin(), folders.end());
  auto found = std::find_if(folders.begin(), folders.end(), [&](const auto& f) { return f.first == name; });
  if (found == folders.end()) {
    found = std::find_if(folders.begin(), folders.end(), [&](const auto& f) { return folded(f.first) == folded(name); });
  }
  if (found == folders.end()) {
    std::string there;
    for (const auto& f : folders) there += (there.empty() ? "" : ", ") + f.first;
    return std::unexpected("there is no voicebank folder '" + name + "' in '" + utf8(folder_) + "'" +
                           (there.empty() ? std::string() : " (found: " + there + ")"));
  }
  auto bank = load_voicebank(found->second);
  if (!bank) return std::unexpected("cannot load the voicebank '" + name + "': " + bank.error());
  if (bank->entry_count() == 0) return std::unexpected("the folder '" + name + "' has no voicebank entries (no oto.ini)");
  auto& slot = loaded_[name];
  slot = std::make_unique<Voicebank>(std::move(*bank));
  return slot.get();
}

}  // namespace lvce::voicebank
