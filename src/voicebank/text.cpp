#include <lvce/voicebank/text.hpp>

#include <cstdint>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <cerrno>
#include <iconv.h>
#endif

namespace lvce::voicebank {
namespace {

constexpr std::size_t kNpos = static_cast<std::size_t>(-1);

// Returns the offset of the first invalid UTF-8 sequence, or kNpos if the input is valid.
std::size_t find_invalid_utf8(std::string_view s) noexcept {
  std::size_t i = 0;
  while (i < s.size()) {
    const auto c = static_cast<unsigned char>(s[i]);
    if (c < 0x80) {
      ++i;
      continue;
    }
    std::size_t len = 0;
    std::uint32_t cp = 0;
    if (c >= 0xC2 && c <= 0xDF) {
      len = 2;
      cp = c & 0x1Fu;
    } else if (c >= 0xE0 && c <= 0xEF) {
      len = 3;
      cp = c & 0x0Fu;
    } else if (c >= 0xF0 && c <= 0xF4) {
      len = 4;
      cp = c & 0x07u;
    } else {
      return i;
    }
    if (i + len > s.size()) return i;
    for (std::size_t k = 1; k < len; ++k) {
      const auto cc = static_cast<unsigned char>(s[i + k]);
      if ((cc & 0xC0u) != 0x80u) return i;
      cp = (cp << 6) | (cc & 0x3Fu);
    }
    if ((len == 3 && cp < 0x800) || (len == 4 && (cp < 0x10000 || cp > 0x10FFFF)) ||
        (cp >= 0xD800 && cp <= 0xDFFF)) {
      return i;
    }
    i += len;
  }
  return kNpos;
}

std::string_view strip_utf8_bom(std::string_view s) noexcept {
  if (s.size() >= 3 && static_cast<unsigned char>(s[0]) == 0xEF &&
      static_cast<unsigned char>(s[1]) == 0xBB && static_cast<unsigned char>(s[2]) == 0xBF) {
    s.remove_prefix(3);
  }
  return s;
}

#if defined(_WIN32)
std::expected<std::string, std::string> cp932_to_utf8(std::string_view in) {
  if (in.empty()) return std::string{};
  const int n = static_cast<int>(in.size());
  const int wlen = MultiByteToWideChar(932, MB_ERR_INVALID_CHARS, in.data(), n, nullptr, 0);
  if (wlen <= 0) return std::unexpected("invalid CP932 byte sequence");
  std::wstring wide(static_cast<std::size_t>(wlen), L'\0');
  MultiByteToWideChar(932, MB_ERR_INVALID_CHARS, in.data(), n, wide.data(), wlen);
  const int ulen = WideCharToMultiByte(CP_UTF8, 0, wide.data(), wlen, nullptr, 0, nullptr, nullptr);
  if (ulen <= 0) return std::unexpected("UTF-16 to UTF-8 conversion failed");
  std::string out(static_cast<std::size_t>(ulen), '\0');
  WideCharToMultiByte(CP_UTF8, 0, wide.data(), wlen, out.data(), ulen, nullptr, nullptr);
  return out;
}
#else
std::expected<std::string, std::string> cp932_to_utf8(std::string_view in) {
  if (in.empty()) return std::string{};
  iconv_t cd = iconv_open("UTF-8", "CP932");
  if (cd == reinterpret_cast<iconv_t>(-1)) return std::unexpected("iconv: CP932 is not available");
  std::string out(in.size() * 3 + 16, '\0');  // every CP932 unit becomes at most 3 UTF-8 bytes
  char* ip = const_cast<char*>(in.data());
  std::size_t il = in.size();
  char* op = out.data();
  std::size_t ol = out.size();
  const std::size_t r = iconv(cd, &ip, &il, &op, &ol);
  iconv_close(cd);
  if (r == static_cast<std::size_t>(-1)) {
    return std::unexpected("invalid CP932 byte sequence at offset " +
                           std::to_string(in.size() - il));
  }
  out.resize(out.size() - ol);
  return out;
}
#endif

}  // namespace

std::expected<std::string, std::string> decode_to_utf8(std::string_view bytes,
                                                       TextEncoding encoding) {
  switch (encoding) {
    case TextEncoding::Utf8: {
      bytes = strip_utf8_bom(bytes);
      if (const auto bad = find_invalid_utf8(bytes); bad != kNpos) {
        return std::unexpected("invalid UTF-8 byte sequence at offset " + std::to_string(bad));
      }
      return std::string(bytes);
    }
    case TextEncoding::Cp932:
      return cp932_to_utf8(bytes);
  }
  return std::unexpected("unknown encoding");
}

TextEncoding detect_text_encoding(std::string_view bytes) noexcept {
  if (bytes.size() != strip_utf8_bom(bytes).size()) return TextEncoding::Utf8;
  return find_invalid_utf8(bytes) == kNpos ? TextEncoding::Utf8 : TextEncoding::Cp932;
}

std::string normalize_path_separators(std::string_view path) {
  std::string out(path);
  for (char& c : out) {
    if (c == '\\') c = '/';
  }
  return out;
}

}  // namespace lvce::voicebank
