#pragma once
// Builds ZIP archives in memory for tests, including deliberately odd or hostile ones.
#include <cstdint>
#include <string>
#include <vector>

#include <lvce/voicebank/inflate.hpp>

namespace lvce::testing {

struct ZipSpec {
  std::string raw_name;
  std::string data;            // uncompressed content
  std::string packed;          // used when method == 8: the raw deflate stream for `data`
  std::uint16_t method = 0;    // 0 stored, 8 deflate
  std::uint16_t flags = 0;
  std::string extra;           // central-directory (and local) extra field
  std::uint32_t ext_attr = 0;
  std::uint16_t made_by = 20;  // host in the high byte (3 = Unix)
  std::int64_t crc_override = -1;
  std::uint32_t declared_size_override = 0xFFFFFFFFu;  // sentinel = use real size
  std::string local_name_override;                      // if non-empty, differs from the CD name
};

inline void put16(std::string& s, std::uint32_t v) {
  s += static_cast<char>(v & 0xFF);
  s += static_cast<char>((v >> 8) & 0xFF);
}
inline void put32(std::string& s, std::uint32_t v) {
  put16(s, v & 0xFFFF);
  put16(s, v >> 16);
}

// Info-ZIP Unicode Path extra field for `raw_name`.
inline std::string unicode_path_extra(const std::string& raw_name, const std::string& utf8_name,
                                      std::int64_t crc_override = -1) {
  std::string body;
  body += '\x01';
  put32(body, crc_override >= 0 ? static_cast<std::uint32_t>(crc_override) : lvce::voicebank::crc32(raw_name));
  body += utf8_name;
  std::string out;
  put16(out, 0x7075);
  put16(out, static_cast<std::uint32_t>(body.size()));
  return out + body;
}

inline std::string build_zip(const std::vector<ZipSpec>& specs, const std::string& comment = {}) {
  std::string out, cd;
  for (const auto& s : specs) {
    const std::uint32_t offset = static_cast<std::uint32_t>(out.size());
    const std::string payload = s.method == 8 ? s.packed : s.data;
    const std::uint32_t crc = s.crc_override >= 0 ? static_cast<std::uint32_t>(s.crc_override) : lvce::voicebank::crc32(s.data);
    const std::string& lname = s.local_name_override.empty() ? s.raw_name : s.local_name_override;
    out += "PK\x03\x04";
    put16(out, 20);
    put16(out, s.flags);
    put16(out, s.method);
    put32(out, 0);  // time/date
    put32(out, crc);
    put32(out, static_cast<std::uint32_t>(payload.size()));
    put32(out, static_cast<std::uint32_t>(s.data.size()));
    put16(out, static_cast<std::uint32_t>(lname.size()));
    put16(out, static_cast<std::uint32_t>(s.extra.size()));
    out += lname;
    out += s.extra;
    out += payload;

    cd += "PK\x01\x02";
    put16(cd, s.made_by);
    put16(cd, 20);
    put16(cd, s.flags);
    put16(cd, s.method);
    put32(cd, 0);
    put32(cd, crc);
    put32(cd, static_cast<std::uint32_t>(payload.size()));
    put32(cd, s.declared_size_override != 0xFFFFFFFFu ? s.declared_size_override : static_cast<std::uint32_t>(s.data.size()));
    put16(cd, static_cast<std::uint32_t>(s.raw_name.size()));
    put16(cd, static_cast<std::uint32_t>(s.extra.size()));
    put16(cd, 0);  // comment
    put16(cd, 0);  // disk
    put16(cd, 0);  // internal attrs
    put32(cd, s.ext_attr);
    put32(cd, offset);
    cd += s.raw_name;
    cd += s.extra;
  }
  const std::uint32_t cd_off = static_cast<std::uint32_t>(out.size());
  out += cd;
  out += "PK\x05\x06";
  put16(out, 0);
  put16(out, 0);
  put16(out, static_cast<std::uint32_t>(specs.size()));
  put16(out, static_cast<std::uint32_t>(specs.size()));
  put32(out, static_cast<std::uint32_t>(cd.size()));
  put32(out, cd_off);
  put16(out, static_cast<std::uint32_t>(comment.size()));
  out += comment;
  return out;
}

}  // namespace lvce::testing
