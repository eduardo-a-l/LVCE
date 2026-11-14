#include <lvce/voicebank/zip.hpp>

#include <algorithm>
#include <cstring>
#include <fstream>
#include <map>
#include <set>

#include <lvce/voicebank/inflate.hpp>
#include <lvce/voicebank/text.hpp>

namespace lvce::voicebank {

// ---- byte sources ------------------------------------------------------------------------------

struct ZipArchive::Source {
  virtual ~Source() = default;
  [[nodiscard]] virtual std::uint64_t size() const = 0;
  [[nodiscard]] virtual bool read_at(std::uint64_t offset, char* buf, std::size_t n) const = 0;
};

namespace {

using Source = ZipArchive::Source;

class MemorySource final : public Source {
 public:
  explicit MemorySource(std::string b) : bytes_(std::move(b)) {}
  std::uint64_t size() const override { return bytes_.size(); }
  bool read_at(std::uint64_t off, char* buf, std::size_t n) const override {
    if (off > bytes_.size() || n > bytes_.size() - off) return false;
    std::memcpy(buf, bytes_.data() + off, n);
    return true;
  }

 private:
  std::string bytes_;
};

class FileSource final : public Source {
 public:
  FileSource(const std::filesystem::path& p, std::uint64_t size) : f_(p, std::ios::binary), size_(size) {}
  bool ok() const { return static_cast<bool>(f_); }
  std::uint64_t size() const override { return size_; }
  bool read_at(std::uint64_t off, char* buf, std::size_t n) const override {
    if (off > size_ || n > size_ - off) return false;
    f_.clear();
    f_.seekg(static_cast<std::streamoff>(off));
    f_.read(buf, static_cast<std::streamsize>(n));
    return static_cast<bool>(f_);
  }

 private:
  mutable std::ifstream f_;
  std::uint64_t size_;
};

std::uint32_t u16(const std::string& b, std::size_t o) {
  return static_cast<unsigned char>(b[o]) | (static_cast<std::uint32_t>(static_cast<unsigned char>(b[o + 1])) << 8);
}
std::uint32_t u32(const std::string& b, std::size_t o) { return u16(b, o) | (u16(b, o + 2) << 16); }

bool is_ascii(std::string_view s) {
  for (const char c : s) {
    if (static_cast<unsigned char>(c) >= 0x80) return false;
  }
  return true;
}

std::string escape_bytes(std::string_view raw) {
  static const char* hex = "0123456789ABCDEF";
  std::string out;
  for (const char c : raw) {
    const auto u = static_cast<unsigned char>(c);
    if (u >= 0x20 && u < 0x7F && c != '%') {
      out += c;
    } else {
      out += '%';
      out += hex[u >> 4];
      out += hex[u & 15];
    }
  }
  return out;
}

// Info-ZIP Unicode Path extra field (0x7075): version 1, CRC-32 of the header name, UTF-8 name.
// Returns the name only if the field is well-formed and belongs to this header name.
std::optional<std::string> unicode_path(const std::string& extra, std::string_view raw_name, bool& malformed) {
  std::size_t p = 0;
  while (p + 4 <= extra.size()) {
    const std::uint32_t id = u16(extra, p), len = u16(extra, p + 2);
    p += 4;
    if (p + len > extra.size()) break;
    if (id == 0x7075) {
      if (len < 5 || static_cast<unsigned char>(extra[p]) != 1) {
        malformed = true;
        return std::nullopt;
      }
      const std::uint32_t crc = u32(extra, p + 1);
      std::string name = extra.substr(p + 5, len - 5);
      if (crc != crc32(raw_name) || name.empty() || !decode_to_utf8(name, TextEncoding::Utf8)) {
        malformed = true;
        return std::nullopt;
      }
      return name;
    }
    p += len;
  }
  return std::nullopt;
}

}  // namespace

struct ZipAccess {
  static std::expected<ZipArchive, std::string> build(std::shared_ptr<Source> src, const ZipOpenOptions& opt);
};

NameCandidates name_candidates(std::string_view raw) {
  NameCandidates c;
  if (auto u = decode_to_utf8(raw, TextEncoding::Utf8)) c.utf8 = std::move(*u);
  if (auto s = decode_to_utf8(raw, TextEncoding::Cp932)) c.cp932 = std::move(*s);
  return c;
}

std::expected<ZipArchive, std::string> ZipAccess::build(std::shared_ptr<Source> src, const ZipOpenOptions& opt) {
  const std::uint64_t total = src->size();
  if (total < 22) return std::unexpected("not a ZIP archive (file is too small)");

  // --- end of central directory ---
  const std::uint64_t tail_len = std::min<std::uint64_t>(total, 22 + 65535);
  std::string tail(static_cast<std::size_t>(tail_len), '\0');
  if (!src->read_at(total - tail_len, tail.data(), tail.size())) return std::unexpected("cannot read the archive");
  std::size_t eocd = std::string::npos;
  for (std::size_t i = tail.size() - 22 + 1; i-- > 0;) {
    if (std::memcmp(tail.data() + i, "PK\x05\x06", 4) == 0 && i + 22 + u16(tail, i + 20) == tail.size()) {
      eocd = i;
      break;
    }
  }
  if (eocd == std::string::npos) return std::unexpected("not a ZIP archive (no end-of-central-directory record)");
  const std::uint64_t eocd_abs = total - tail_len + eocd;

  const std::uint32_t disk = u16(tail, eocd + 4), cd_disk = u16(tail, eocd + 6);
  const std::uint32_t n_disk = u16(tail, eocd + 8), n_total = u16(tail, eocd + 10);
  const std::uint32_t cd_size = u32(tail, eocd + 12), cd_off = u32(tail, eocd + 16);
  if (disk != 0 || cd_disk != 0 || n_disk != n_total) return std::unexpected("multi-disk ZIP archives are not supported");
  if (n_total == 0xFFFF || cd_size == 0xFFFFFFFFu || cd_off == 0xFFFFFFFFu) {
    return std::unexpected("ZIP64 archives are not supported");
  }
  if (eocd >= 20 && std::memcmp(tail.data() + eocd - 20, "PK\x06\x07", 4) == 0) {
    return std::unexpected("ZIP64 archives are not supported");
  }
  if (static_cast<std::uint64_t>(cd_off) + cd_size > eocd_abs) return std::unexpected("central directory lies outside the archive");
  if (cd_size > (64U << 20)) return std::unexpected("central directory is unreasonably large");

  std::string cd(cd_size, '\0');
  if (!src->read_at(cd_off, cd.data(), cd.size())) return std::unexpected("cannot read the central directory");

  ZipArchive ar;
  ar.source_ = src;

  struct Raw {
    ZipEntry e;
    std::string extra;
    std::uint32_t flags = 0;
  };
  std::vector<Raw> raws;
  std::size_t p = 0;
  for (std::uint32_t i = 0; i < n_total; ++i) {
    const std::string where = "central directory entry " + std::to_string(i);
    if (p + 46 > cd.size() || std::memcmp(cd.data() + p, "PK\x01\x02", 4) != 0) return std::unexpected(where + " is corrupt");
    Raw r;
    const std::uint32_t made_by = u16(cd, p + 4);
    r.flags = u16(cd, p + 8);
    r.e.method = static_cast<std::uint16_t>(u16(cd, p + 10));
    r.e.crc32 = u32(cd, p + 16);
    r.e.compressed_size = u32(cd, p + 20);
    r.e.size = u32(cd, p + 24);
    const std::uint32_t nlen = u16(cd, p + 28), elen = u16(cd, p + 30), clen = u16(cd, p + 32);
    const std::uint32_t ext_attr = u32(cd, p + 38);
    r.e.local_offset = u32(cd, p + 42);
    if (r.e.compressed_size == 0xFFFFFFFFu || r.e.size == 0xFFFFFFFFu || r.e.local_offset == 0xFFFFFFFFu) {
      return std::unexpected("ZIP64 archives are not supported");
    }
    if (p + 46 + nlen + elen + clen > cd.size()) return std::unexpected(where + " is corrupt");
    r.e.raw_name = cd.substr(p + 46, nlen);
    r.extra = cd.substr(p + 46 + nlen, elen);
    r.e.encrypted = (r.flags & 1U) != 0;
    // Host 3 = Unix: the high 16 bits of the external attributes hold st_mode.
    r.e.is_symlink = (made_by >> 8) == 3 && ((ext_attr >> 16) & 0170000U) == 0120000U;
    raws.push_back(std::move(r));
    p += 46 + nlen + elen + clen;
  }

  // --- decide how to decode names that carry no Unicode information ---
  bool all_legacy_utf8 = true;
  for (const auto& r : raws) {
    bool bad = false;
    if (is_ascii(r.e.raw_name) || (r.flags & 0x800U) != 0 || unicode_path(r.extra, r.e.raw_name, bad)) continue;
    if (!decode_to_utf8(r.e.raw_name, TextEncoding::Utf8)) all_legacy_utf8 = false;
  }
  const bool use_utf8 = opt.names == NameEncoding::Utf8 || (opt.names == NameEncoding::Auto && all_legacy_utf8);
  ar.legacy_encoding_ = use_utf8 ? NameEncoding::Utf8 : NameEncoding::Cp932;

  for (auto& r : raws) {
    ZipEntry& e = r.e;
    bool malformed = false;
    std::optional<std::string> decoded;
    if (is_ascii(e.raw_name)) {
      decoded = e.raw_name;
      e.name_source = NameSource::Ascii;
    } else if (auto uni = unicode_path(r.extra, e.raw_name, malformed)) {
      decoded = std::move(*uni);
      e.name_source = NameSource::UnicodeExtraField;
    } else if ((r.flags & 0x800U) != 0) {
      if (auto d = decode_to_utf8(e.raw_name, TextEncoding::Utf8)) decoded = std::move(*d);
      e.name_source = NameSource::Utf8Flag;
    } else {
      const TextEncoding enc = use_utf8 ? TextEncoding::Utf8 : TextEncoding::Cp932;
      if (auto d = decode_to_utf8(e.raw_name, enc)) decoded = std::move(*d);
      if (opt.names == NameEncoding::Auto) e.name_source = use_utf8 ? NameSource::DetectedUtf8 : NameSource::DetectedCp932;
      else e.name_source = use_utf8 ? NameSource::ForcedUtf8 : NameSource::ForcedCp932;
      const auto c = name_candidates(e.raw_name);
      if (c.utf8 && c.cp932 && *c.utf8 != *c.cp932) ar.ambiguous_ = true;
    }
    if (malformed) ar.warnings_.push_back("ignored a malformed Unicode path field on '" + escape_bytes(e.raw_name) + "'");
    if (decoded) {
      e.name = std::move(*decoded);
      e.name_ok = true;
    } else {
      e.name = escape_bytes(e.raw_name);
      e.name_source = NameSource::Undecodable;
      e.name_ok = false;
    }
    // Convert separators only after decoding: in CP932 0x5C can be the second byte of a character.
    if (e.name.find('\\') != std::string::npos) {
      e.had_backslashes = true;
      std::replace(e.name.begin(), e.name.end(), '\\', '/');
    }
    e.is_directory = !e.name.empty() && e.name.back() == '/';
  }

  // --- overlapping entries are a classic zip-bomb construction ---
  std::vector<std::pair<std::uint64_t, std::uint64_t>> spans;
  for (const auto& r : raws) {
    spans.emplace_back(r.e.local_offset, r.e.local_offset + 30 + r.e.raw_name.size() + r.e.compressed_size);
  }
  std::sort(spans.begin(), spans.end());
  for (std::size_t i = 1; i < spans.size(); ++i) {
    if (spans[i].first < spans[i - 1].second) return std::unexpected("archive entries overlap (possible zip bomb)");
  }

  for (auto& r : raws) ar.entries_.push_back(std::move(r.e));
  return ar;
}

std::expected<ZipArchive, std::string> ZipArchive::open_memory(std::string bytes, const ZipOpenOptions& options) {
  return ZipAccess::build(std::make_shared<MemorySource>(std::move(bytes)), options);
}

std::expected<ZipArchive, std::string> ZipArchive::open(const std::filesystem::path& path, const ZipOpenOptions& options) {
  std::error_code ec;
  const auto size = std::filesystem::file_size(path, ec);
  if (ec) return std::unexpected("cannot open " + path.string() + ": " + ec.message());
  auto src = std::make_shared<FileSource>(path, size);
  if (!src->ok()) return std::unexpected("cannot open " + path.string());
  return ZipAccess::build(std::move(src), options);
}

std::expected<std::string, std::string> ZipArchive::read(std::size_t index, std::uint64_t max_size) const {
  if (index >= entries_.size()) return std::unexpected("no such entry");
  const ZipEntry& e = entries_[index];
  if (e.encrypted) return std::unexpected("encrypted entries are not supported");
  if (e.method != 0 && e.method != 8) return std::unexpected("unsupported compression method " + std::to_string(e.method));
  if (e.size > max_size) return std::unexpected("entry is larger than the allowed size");
  if (e.method == 0 && e.compressed_size != e.size) return std::unexpected("stored entry has inconsistent sizes");

  std::string head(30, '\0');
  if (!source_->read_at(e.local_offset, head.data(), 30) || std::memcmp(head.data(), "PK\x03\x04", 4) != 0) {
    return std::unexpected("local header is missing or corrupt");
  }
  const std::uint32_t nlen = u16(head, 26), elen = u16(head, 28);
  std::string local_name(nlen, '\0');
  if (!source_->read_at(e.local_offset + 30, local_name.data(), nlen) || local_name != e.raw_name) {
    return std::unexpected("local header does not match the central directory");
  }
  const std::uint64_t data_start = e.local_offset + 30 + nlen + elen;
  if (data_start > source_->size() || e.compressed_size > source_->size() - data_start) {
    return std::unexpected("entry data lies outside the archive");
  }
  std::string packed(static_cast<std::size_t>(e.compressed_size), '\0');
  if (!source_->read_at(data_start, packed.data(), packed.size())) return std::unexpected("cannot read entry data");

  std::string data;
  if (e.method == 0) {
    data = std::move(packed);
  } else {
    auto r = inflate_raw(packed, static_cast<std::size_t>(e.size));
    if (!r) return std::unexpected(r.error());
    data = std::move(*r);
  }
  if (data.size() != e.size) return std::unexpected("decompressed size does not match the archive");
  if (crc32(data) != e.crc32) return std::unexpected("CRC-32 mismatch (entry is corrupt)");
  return data;
}

// ---- path safety ---------------------------------------------------------------------------------

std::optional<std::string> unsafe_path_reason(std::string_view name) {
  while (!name.empty() && name.back() == '/') name.remove_suffix(1);
  if (name.empty()) return "empty name";
  if (name.front() == '/') return "absolute path";
  std::size_t pos = 0;
  while (pos <= name.size()) {
    const auto slash = name.find('/', pos);
    const std::string_view comp = name.substr(pos, slash == std::string_view::npos ? std::string_view::npos : slash - pos);
    pos = slash == std::string_view::npos ? name.size() + 1 : slash + 1;
    if (comp.empty() || comp == ".") continue;
    if (comp == "..") return "parent directory reference";
    if (comp.size() > 255) return "path component too long";
    for (const char c : comp) {
      if (static_cast<unsigned char>(c) < 0x20 || c == 0x7F) return "control character in name";
      if (c == ':') return "drive letter or stream separator";
      if (c == '*' || c == '?' || c == '"' || c == '<' || c == '>' || c == '|') return "character not allowed on Windows";
    }
    if (comp.back() == '.' || comp.back() == ' ') return "trailing dot or space";
    std::string stem(comp.substr(0, comp.find('.')));
    for (char& c : stem) {
      if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
    }
    while (!stem.empty() && stem.back() == ' ') stem.pop_back();
    static const std::set<std::string> reserved = {"CON", "PRN", "AUX", "NUL", "COM1", "COM2", "COM3", "COM4", "COM5",
                                                    "COM6", "COM7", "COM8", "COM9", "LPT1", "LPT2", "LPT3", "LPT4",
                                                    "LPT5", "LPT6", "LPT7", "LPT8", "LPT9"};
    if (reserved.count(stem)) return "reserved Windows device name";
  }
  return std::nullopt;
}

// ---- preview ---------------------------------------------------------------------------------------

namespace {

std::string lower_ascii(std::string s) {
  for (char& c : s) {
    if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
  }
  return s;
}

std::string_view base_name(std::string_view p) {
  const auto s = p.rfind('/');
  return s == std::string_view::npos ? p : p.substr(s + 1);
}

bool ends_with(const std::string& s, std::string_view suffix) {
  return s.size() >= suffix.size() && s.compare(s.size() - suffix.size(), suffix.size(), suffix) == 0;
}

}  // namespace

ZipPreview make_preview(const ZipArchive& archive) {
  ZipPreview pv;
  auto add_sat = [](std::uint64_t& acc, std::uint64_t v) { acc = acc > UINT64_MAX - v ? UINT64_MAX : acc + v; };

  std::set<std::string> exact, folded;
  std::set<std::string> roots;
  bool root_applies = true;
  const auto& entries = archive.entries();
  for (std::size_t i = 0; i < entries.size(); ++i) {
    const ZipEntry& e = entries[i];
    if (e.is_directory) ++pv.directory_count; else ++pv.file_count;
    add_sat(pv.total_size, e.size);
    add_sat(pv.total_compressed, e.compressed_size);

    if (!e.name_ok) {
      pv.unsafe_entries.push_back({i, "name cannot be decoded with the chosen encoding"});
    } else if (auto reason = unsafe_path_reason(e.name)) {
      pv.unsafe_entries.push_back({i, *reason});
    }
    if (e.is_symlink) pv.unsafe_entries.push_back({i, "symbolic link"});
    if (e.encrypted) pv.warnings.push_back("'" + e.name + "' is encrypted and cannot be read");
    if (e.method != 0 && e.method != 8) pv.warnings.push_back("'" + e.name + "' uses an unsupported compression method");

    const std::string lname = lower_ascii(e.name);
    if (!exact.insert(e.name).second) pv.warnings.push_back("duplicate entry '" + e.name + "'");
    else if (!folded.insert(lname).second) pv.warnings.push_back("'" + e.name + "' differs from another entry only by letter case");

    if (e.is_directory) {
      // directories do not classify content
    } else {
      const std::string base = lower_ascii(std::string(base_name(e.name)));
      if (base == "oto.ini") pv.oto_ini_paths.push_back(e.name);
      else if (base == "character.txt" && !pv.character_txt) pv.character_txt = e.name;
      else if (base == "prefix.map" && !pv.prefix_map) pv.prefix_map = e.name;
      else if (ends_with(lname, ".wav")) ++pv.wav_count;
      else if (ends_with(lname, ".frq")) ++pv.frq_count;
    }

    const auto slash = e.name.find('/');
    if (slash == std::string::npos) {
      if (!e.is_directory) root_applies = false;
      else roots.insert(e.name.substr(0, e.name.size() - 1));
    } else {
      roots.insert(e.name.substr(0, slash));
    }
  }
  if (root_applies && roots.size() == 1) pv.common_root = *roots.begin();
  pv.looks_like_voicebank = !pv.oto_ini_paths.empty();

  bool any_backslash = false;
  for (const auto& e : entries) any_backslash = any_backslash || e.had_backslashes;
  if (any_backslash) pv.warnings.push_back("some entry names use backslash separators; they were converted to '/'");
  if (archive.names_ambiguous()) {
    pv.warnings.push_back(
        "file names without Unicode information could be read as either UTF-8 or CP932; please confirm the names look right");
  }
  for (const auto& w : archive.warnings()) pv.warnings.push_back(w);
  if (!pv.looks_like_voicebank) pv.warnings.push_back("no oto.ini found: this may not be a UTAU voicebank");
  return pv;
}

}  // namespace lvce::voicebank
