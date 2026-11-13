#include <lvce/voicebank/loader.hpp>

#include <lvce/core/note_name.hpp>

#include <algorithm>
#include <fstream>
#include <iterator>
#include <system_error>

namespace lvce::voicebank {
namespace fs = std::filesystem;
namespace {

std::string to_utf8(const fs::path& p) {
  const auto u = p.generic_u8string();
  return std::string(u.begin(), u.end());
}

fs::path from_utf8(std::string_view s) {
  return fs::path(std::u8string(s.begin(), s.end()));
}

std::string ascii_lower(std::string s) {
  for (char& c : s) {
    if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
  }
  return s;
}

bool read_file(const fs::path& p, std::string& out) {
  std::ifstream in(p, std::ios::binary);
  if (!in) return false;
  out.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
  return true;
}

bool is_oto_ini(const fs::path& p) {
  const auto n = p.filename().generic_u8string();
  return ascii_lower(std::string(n.begin(), n.end())) == "oto.ini";
}

}  // namespace

const std::vector<AliasRef>& Voicebank::lookup(std::string_view alias) const {
  static const std::vector<AliasRef> kNone;
  const auto it = index_.find(std::string(alias));
  return it == index_.end() ? kNone : it->second;
}

AliasResolution Voicebank::resolve(int midi_note, std::string_view lyric) const {
  AliasResolution r;
  if (prefix_map.find(midi_note) != nullptr) {
    std::string mapped_alias = prefix_map.apply(midi_note, lyric);
    const auto& mapped = lookup(mapped_alias);
    if (!mapped.empty()) {
      r.alias = std::move(mapped_alias);
      r.refs = &mapped;
      r.mapped = true;
      return r;
    }
    r.fell_back = true;
  }
  r.alias = std::string(lyric);
  r.refs = &lookup(lyric);
  return r;
}

std::size_t Voicebank::entry_count() const noexcept {
  std::size_t n = 0;
  for (const auto& f : oto_files) n += f.entries.size();
  return n;
}

std::expected<Voicebank, std::string> load_voicebank(const fs::path& root,
                                                     const LoadOptions& options) {
  std::error_code ec;
  if (!fs::is_directory(root, ec)) {
    return std::unexpected("voicebank root is not a directory: " + to_utf8(root));
  }
  Voicebank vb;
  vb.root = root;
  auto diag = [&](Diagnostic::Severity s, const fs::path& file, std::uint32_t line,
                  std::string msg) {
    vb.diagnostics.push_back({s, to_utf8(fs::relative(file, root, ec)), line, std::move(msg)});
  };

  // --- discover oto.ini files (deterministic order) ---
  std::vector<fs::path> oto_paths;
  std::vector<fs::path> character_paths;
  for (fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, ec), end;
       it != end; it.increment(ec)) {
    if (ec) break;
    if (!it->is_regular_file(ec)) continue;
    if (is_oto_ini(it->path())) oto_paths.push_back(it->path());
    const auto n = it->path().filename().generic_u8string();
    if (it->path().parent_path() == root && ascii_lower(std::string(n.begin(), n.end())) == "character.txt") {
      character_paths.push_back(it->path());
    }
  }
  std::sort(oto_paths.begin(), oto_paths.end());

  // character.txt may sit in the root or one level down (common in zipped banks): prefer the root.
  if (character_paths.empty()) {
    for (fs::directory_iterator it(root, ec), end; it != end; it.increment(ec)) {
      if (ec) break;
      if (!it->is_directory(ec)) continue;
      const auto candidate = it->path() / "character.txt";
      if (fs::is_regular_file(candidate, ec)) {
        character_paths.push_back(candidate);
        break;
      }
    }
  }
  if (!character_paths.empty()) {
    std::string bytes;
    if (read_file(character_paths.front(), bytes)) {
      const auto enc = options.encoding.value_or(detect_text_encoding(bytes));
      if (auto text = decode_to_utf8(bytes, enc)) {
        vb.character = parse_character(*text);
      } else {
        diag(Diagnostic::Severity::Error, character_paths.front(), 0, "character.txt: " + text.error());
      }
    }
  }

  // prefix.map lives in the bank root.
  fs::path prefix_map_path;
  for (fs::directory_iterator it(root, ec), end; it != end; it.increment(ec)) {
    if (ec) break;
    if (!it->is_regular_file(ec)) continue;
    const auto n = it->path().filename().generic_u8string();
    if (ascii_lower(std::string(n.begin(), n.end())) == "prefix.map") {
      prefix_map_path = it->path();
      break;
    }
  }
  if (!prefix_map_path.empty()) {
    std::string bytes;
    if (!read_file(prefix_map_path, bytes)) {
      diag(Diagnostic::Severity::Error, prefix_map_path, 0, "cannot read file");
    } else if (auto text = decode_to_utf8(bytes, options.encoding.value_or(detect_text_encoding(bytes)))) {
      auto parsed = parse_prefix_map(*text);
      for (auto& d : parsed.diagnostics) {
        d.file = to_utf8(fs::relative(prefix_map_path, root, ec));
        vb.diagnostics.push_back(std::move(d));
      }
      vb.prefix_map = std::move(parsed.map);
    } else {
      diag(Diagnostic::Severity::Error, prefix_map_path, 0, text.error());
    }
  }

  if (oto_paths.empty()) {
    diag(Diagnostic::Severity::Warning, root, 0, "no oto.ini found");
  }

  // --- load each oto.ini ---
  for (const auto& oto_path : oto_paths) {
    std::string bytes;
    if (!read_file(oto_path, bytes)) {
      diag(Diagnostic::Severity::Error, oto_path, 0, "cannot read file");
      continue;
    }
    OtoFile file;
    file.directory = oto_path.parent_path();
    file.encoding = options.encoding.value_or(detect_text_encoding(bytes));
    auto text = decode_to_utf8(bytes, file.encoding);
    if (!text) {
      diag(Diagnostic::Severity::Error, oto_path, 0, text.error());
      continue;
    }
    auto parsed = parse_oto(*text);
    for (auto& d : parsed.diagnostics) {
      d.file = to_utf8(fs::relative(oto_path, root, ec));
      vb.diagnostics.push_back(std::move(d));
    }

    // Lazily built, lowercase-name -> real-name table used only when an exact match fails
    // (case-sensitive filesystems vs. banks authored on Windows).
    std::unordered_map<std::string, std::string> ci_names;
    bool ci_built = false;

    for (auto& entry : parsed.entries) {
      ResolvedEntry r;
      r.sample_path = file.directory / from_utf8(normalize_path_separators(entry.wav_file));
      r.sample_exists = fs::is_regular_file(r.sample_path, ec);
      if (!r.sample_exists && r.sample_path.parent_path() == file.directory) {
        if (!ci_built) {
          for (fs::directory_iterator it(file.directory, ec), end; it != end; it.increment(ec)) {
            if (ec) break;
            const auto n = it->path().filename().generic_u8string();
            std::string name(n.begin(), n.end());
            ci_names.emplace(ascii_lower(name), name);
          }
          ci_built = true;
        }
        const auto wanted = to_utf8(r.sample_path.filename());
        if (const auto hit = ci_names.find(ascii_lower(wanted)); hit != ci_names.end()) {
          r.sample_path = file.directory / from_utf8(hit->second);
          r.sample_exists = true;
          diag(Diagnostic::Severity::Warning, oto_path, entry.line,
               "sample '" + entry.wav_file + "' matched case-insensitively to '" + hit->second + "'");
        }
      }
      if (!r.sample_exists) {
        diag(Diagnostic::Severity::Error, oto_path, entry.line, "sample file not found: " + entry.wav_file);
      }
      r.oto = std::move(entry);
      file.entries.push_back(std::move(r));
    }

    const std::size_t file_index = vb.oto_files.size();
    for (std::size_t i = 0; i < file.entries.size(); ++i) {
      vb.index_[file.entries[i].oto.alias].push_back({file_index, i});
    }
    vb.oto_files.push_back(std::move(file));
  }

  // A prefix.map entry whose prefix/suffix matches no alias in the bank is almost certainly a
  // mistake (or the entries belong to something we cannot see); say so.
  for (const auto& [midi, entry] : vb.prefix_map.entries()) {
    if (entry.prefix.empty() && entry.suffix.empty()) continue;
    bool any = false;
    for (const auto& [alias, refs] : vb.index_) {
      if (alias.size() >= entry.prefix.size() + entry.suffix.size() &&
          alias.compare(0, entry.prefix.size(), entry.prefix) == 0 &&
          alias.compare(alias.size() - entry.suffix.size(), entry.suffix.size(), entry.suffix) == 0) {
        any = true;
        break;
      }
    }
    if (!any) {
      diag(Diagnostic::Severity::Warning, prefix_map_path, 0,
           "no alias in the bank matches the prefix/suffix for " + core::note_name(midi));
    }
  }
  return vb;
}

}  // namespace lvce::voicebank
