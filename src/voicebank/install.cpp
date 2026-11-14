#include <lvce/voicebank/install.hpp>

#include <algorithm>
#include <fstream>
#include <map>
#include <set>
#include <system_error>

namespace lvce::voicebank {
namespace fs = std::filesystem;

namespace {

using Kind = InstallError::Kind;

std::unexpected<InstallError> fail(Kind k, std::string msg, std::vector<std::string> details = {}) {
  return std::unexpected(InstallError{k, std::move(msg), std::move(details)});
}

fs::path from_utf8(const std::string& s) {
  return fs::path(std::u8string(reinterpret_cast<const char8_t*>(s.data()), s.size()));
}

std::string lower_ascii(std::string s) {
  for (char& c : s) {
    if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
  }
  return s;
}

// Splits on '/', drops empty and "." components. ".." cannot occur: unsafe_path_reason rejects it.
std::vector<std::string> components(std::string_view name) {
  std::vector<std::string> out;
  std::size_t pos = 0;
  while (pos <= name.size()) {
    const auto slash = name.find('/', pos);
    const auto comp = name.substr(pos, slash == std::string_view::npos ? std::string_view::npos : slash - pos);
    pos = slash == std::string_view::npos ? name.size() + 1 : slash + 1;
    if (!comp.empty() && comp != ".") out.emplace_back(comp);
  }
  return out;
}

std::string join(const std::vector<std::string>& parts, std::size_t from = 0) {
  std::string out;
  for (std::size_t i = from; i < parts.size(); ++i) {
    if (!out.empty()) out += '/';
    out += parts[i];
  }
  return out;
}

struct TempDir {
  fs::path path;
  bool armed = true;
  ~TempDir() {
    if (armed && !path.empty()) {
      std::error_code ec;
      fs::remove_all(path, ec);
    }
  }
};

}  // namespace

std::expected<InstallPlan, InstallError> plan_install(const ZipArchive& archive, const InstallOptions& opt) {
  const auto& entries = archive.entries();
  if (entries.size() > opt.max_entries) {
    return fail(Kind::LimitExceeded, "archive has " + std::to_string(entries.size()) + " entries (limit " +
                                         std::to_string(opt.max_entries) + ")");
  }

  // 1. Hard refusals: unsafe names and unreadable entries.
  std::vector<std::string> unsafe, unsupported;
  for (const auto& e : entries) {
    if (e.is_symlink) continue;  // skipped below, never created
    if (!e.name_ok) {
      unsafe.push_back(e.name + ": name cannot be decoded (choose a different name encoding)");
    } else if (const auto reason = unsafe_path_reason(e.name)) {
      unsafe.push_back(e.name + ": " + *reason);
    }
    if (e.is_directory) continue;
    if (e.encrypted) unsupported.push_back(e.name + ": encrypted");
    else if (e.method != 0 && e.method != 8) unsupported.push_back(e.name + ": compression method " + std::to_string(e.method));
  }
  if (!unsafe.empty()) return fail(Kind::UnsafeEntries, "archive contains unsafe or undecodable entry names", std::move(unsafe));
  if (!unsupported.empty()) return fail(Kind::UnsupportedEntries, "archive contains entries that cannot be read", std::move(unsupported));

  InstallPlan plan;

  // 2. Optional root stripping, only when one folder really contains everything.
  std::string root;
  if (opt.strip_common_root) root = make_preview(archive).common_root;
  plan.stripped_root = root;

  struct Item {
    std::size_t index;
    std::vector<std::string> parts;
    bool dir;
  };
  std::vector<Item> items;
  for (std::size_t i = 0; i < entries.size(); ++i) {
    const auto& e = entries[i];
    if (e.is_symlink) {
      plan.warnings.push_back("skipped symbolic link '" + e.name + "'");
      continue;
    }
    auto parts = components(e.name);
    if (!root.empty()) {
      if (parts.empty() || parts.front() != root) continue;  // cannot happen when common_root is set
      parts.erase(parts.begin());
    }
    if (parts.empty()) continue;  // the stripped root folder itself
    items.push_back({i, std::move(parts), e.is_directory});
  }

  // 3. Conflicts, after normalization and case folding (Windows and macOS are case-insensitive).
  std::map<std::string, std::string> file_at;  // folded path -> original
  std::set<std::string> dirs_seen;
  std::vector<std::string> conflicts;
  for (const auto& it : items) {
    const std::string rel = join(it.parts);
    const std::string folded = lower_ascii(rel);
    if (it.dir) {
      dirs_seen.insert(folded);
    } else if (const auto f = file_at.find(folded); f != file_at.end()) {
      conflicts.push_back(rel + ": duplicate of '" + f->second + "' (names are compared case-insensitively)");
    } else {
      file_at.emplace(folded, rel);
    }
  }
  for (const auto& [folded, original] : file_at) {
    if (dirs_seen.count(folded)) conflicts.push_back(original + ": is both a file and a folder");
    for (std::size_t slash = folded.find('/'); slash != std::string::npos; slash = folded.find('/', slash + 1)) {
      const std::string parent = folded.substr(0, slash);
      if (file_at.count(parent)) conflicts.push_back(original + ": its parent folder '" + file_at.at(parent) + "' is also a file");
    }
  }
  for (const auto& d : dirs_seen) {
    for (std::size_t slash = d.find('/'); slash != std::string::npos; slash = d.find('/', slash + 1)) {
      const std::string parent = d.substr(0, slash);
      if (file_at.count(parent)) conflicts.push_back(d + ": its parent folder '" + file_at.at(parent) + "' is also a file");
    }
  }
  if (!conflicts.empty()) return fail(Kind::Conflict, "archive contains conflicting names", std::move(conflicts));

  // 4. Size limits (checked on declared sizes; the reader enforces them again while decoding).
  std::vector<std::string> too_big;
  for (const auto& it : items) {
    if (it.dir) continue;
    const auto& e = entries[it.index];
    if (e.size > opt.max_file_size) too_big.push_back(e.name + ": " + std::to_string(e.size) + " bytes exceeds the per-file limit");
    if (plan.total_size > UINT64_MAX - e.size) return fail(Kind::LimitExceeded, "total size overflows");
    plan.total_size += e.size;
    ++plan.file_count;
  }
  if (!too_big.empty()) return fail(Kind::LimitExceeded, "archive contains files over the size limit", std::move(too_big));
  if (plan.total_size > opt.max_total_size) {
    return fail(Kind::LimitExceeded, "archive expands to " + std::to_string(plan.total_size) + " bytes (limit " +
                                         std::to_string(opt.max_total_size) + ")");
  }

  std::set<std::string> emitted_dirs;
  for (const auto& it : items) {
    const std::string rel = join(it.parts);
    if (it.dir && !emitted_dirs.insert(lower_ascii(rel)).second) continue;
    plan.entries.push_back({it.index, rel, it.dir});
  }
  return plan;
}

std::expected<InstallResult, InstallError> install_zip(const ZipArchive& archive, const fs::path& destination,
                                                       const InstallOptions& opt, std::stop_token stop) {
  if (destination.filename().empty()) return fail(Kind::InvalidDestination, "destination has no folder name");
  std::error_code ec;
  const bool exists = fs::exists(destination, ec);
  if (exists) {
    if (!fs::is_directory(destination, ec)) return fail(Kind::InvalidDestination, destination.string() + " exists and is not a folder");
    if (!fs::is_empty(destination, ec)) return fail(Kind::InvalidDestination, destination.string() + " already exists and is not empty");
  }

  auto plan = plan_install(archive, opt);
  if (!plan) return std::unexpected(plan.error());
  if (stop.stop_requested()) return fail(Kind::Cancelled, "installation cancelled");

  const fs::path parent = destination.has_parent_path() ? destination.parent_path() : fs::path(".");
  fs::create_directories(parent, ec);
  if (ec) return fail(Kind::InvalidDestination, "cannot create " + parent.string() + ": " + ec.message());

  TempDir temp;
  for (int attempt = 0; attempt < 100; ++attempt) {
    fs::path candidate = destination;
    candidate += ".lvce-tmp-" + std::to_string(attempt);
    if (fs::create_directory(candidate, ec)) {
      temp.path = candidate;
      break;
    }
    if (ec) return fail(Kind::Io, "cannot create a temporary folder next to the destination: " + ec.message());
  }
  if (temp.path.empty()) return fail(Kind::Io, "no free temporary folder name next to the destination");

  InstallResult result;
  result.warnings = plan->warnings;
  InstallProgress progress;
  progress.files_total = plan->file_count;
  progress.bytes_total = plan->total_size;

  for (const auto& item : plan->entries) {
    if (stop.stop_requested()) return fail(Kind::Cancelled, "installation cancelled");
    const fs::path target = temp.path / from_utf8(item.relative_path);
#ifdef _WIN32
    if (target.native().size() > 255) {
      return fail(Kind::Io, "path too long for Windows: " + item.relative_path + " (choose a shorter destination)");
    }
#endif
    // Defence in depth: the normalized target must stay inside the temporary root.
    const auto rel = target.lexically_relative(temp.path);
    if (rel.empty() || *rel.begin() == "..") return fail(Kind::UnsafeEntries, "entry escapes the destination: " + item.relative_path);

    if (item.is_directory) {
      fs::create_directories(target, ec);
      if (ec) return fail(Kind::Io, "cannot create folder " + item.relative_path + ": " + ec.message());
      continue;
    }
    const auto data = archive.read(item.index, opt.max_file_size);
    if (!data) return fail(Kind::ReadFailed, item.relative_path + ": " + data.error());
    fs::create_directories(target.parent_path(), ec);
    if (ec) return fail(Kind::Io, "cannot create folder for " + item.relative_path + ": " + ec.message());
    {
      std::ofstream f(target, std::ios::binary | std::ios::trunc);
      if (!f) return fail(Kind::Io, "cannot create " + item.relative_path);
      f.write(data->data(), static_cast<std::streamsize>(data->size()));
      f.flush();
      if (!f) return fail(Kind::Io, "failed writing " + item.relative_path);
    }
    ++result.files_written;
    result.bytes_written += data->size();
    if (opt.on_progress) {
      progress.files_done = result.files_written;
      progress.bytes_done = result.bytes_written;
      progress.current = item.relative_path;
      opt.on_progress(progress);
    }
  }
  if (stop.stop_requested()) return fail(Kind::Cancelled, "installation cancelled");

  // Everything is written and verified: move into place.
  if (exists) {
    fs::remove(destination, ec);  // an empty directory (checked above); Windows cannot rename onto it
    if (ec) return fail(Kind::Io, "cannot replace empty folder " + destination.string() + ": " + ec.message());
  }
  fs::rename(temp.path, destination, ec);
  if (ec) return fail(Kind::Io, "cannot move the installed files into place: " + ec.message());
  temp.armed = false;
  result.installed_root = destination;
  return result;
}

std::string suggested_folder_name(const ZipPreview& preview, std::string_view archive_stem) {
  std::string name = !preview.common_root.empty() ? preview.common_root : std::string(archive_stem);
  std::string cleaned;
  for (const char c : name) {
    const auto u = static_cast<unsigned char>(c);
    if (c == '/' || c == '\\' || c == ':' || c == '*' || c == '?' || c == '"' || c == '<' || c == '>' || c == '|' || u < 0x20) {
      cleaned += '_';
    } else {
      cleaned += c;
    }
  }
  while (!cleaned.empty() && (cleaned.back() == '.' || cleaned.back() == ' ')) cleaned.pop_back();
  while (!cleaned.empty() && cleaned.front() == ' ') cleaned.erase(cleaned.begin());
  if (cleaned.empty() || cleaned == "." || cleaned == ".." || unsafe_path_reason(cleaned)) return "singer";
  return cleaned;
}

}  // namespace lvce::voicebank
