#include <lvce/project/json.hpp>

#include <charconv>
#include <cmath>
#include <format>

namespace lvce::project {

const Json* Json::find(std::string_view key) const noexcept {
  if (!is_object()) return nullptr;
  for (const auto& [k, v] : as_object()) {
    if (k == key) return &v;
  }
  return nullptr;
}

bool is_valid_utf8(std::string_view s) noexcept {
  std::size_t i = 0;
  while (i < s.size()) {
    const auto b = static_cast<unsigned char>(s[i]);
    std::size_t len = 0;
    std::uint32_t cp = 0;
    if (b < 0x80) { ++i; continue; }
    if (b >= 0xC2 && b <= 0xDF) { len = 2; cp = b & 0x1Fu; }
    else if (b >= 0xE0 && b <= 0xEF) { len = 3; cp = b & 0x0Fu; }
    else if (b >= 0xF0 && b <= 0xF4) { len = 4; cp = b & 0x07u; }
    else return false;
    if (i + len > s.size()) return false;
    for (std::size_t k = 1; k < len; ++k) {
      const auto c = static_cast<unsigned char>(s[i + k]);
      if ((c & 0xC0) != 0x80) return false;
      cp = (cp << 6) | (c & 0x3Fu);
    }
    if (len == 3 && (cp < 0x800 || (cp >= 0xD800 && cp <= 0xDFFF))) return false;
    if (len == 4 && (cp < 0x10000 || cp > 0x10FFFF)) return false;
    i += len;
  }
  return true;
}

namespace {

constexpr int kMaxDepth = 128;

class Parser {
 public:
  explicit Parser(std::string_view t) : t_(t) {}

  std::expected<Json, JsonError> run() {
    skip_ws();
    auto v = value(0);
    if (!v) return v;
    skip_ws();
    if (pos_ != t_.size()) return fail("unexpected content after the JSON value");
    return v;
  }

 private:
  std::unexpected<JsonError> fail(std::string msg) const { return fail_at(pos_, std::move(msg)); }

  std::unexpected<JsonError> fail_at(std::size_t pos, std::string msg) const {
    JsonError e;
    e.message = std::move(msg);
    for (std::size_t i = 0; i < pos && i < t_.size(); ++i) {
      if (t_[i] == '\n') { ++e.line; e.column = 1; } else { ++e.column; }
    }
    return std::unexpected(std::move(e));
  }

  void skip_ws() {
    while (pos_ < t_.size() && (t_[pos_] == ' ' || t_[pos_] == '\t' || t_[pos_] == '\n' || t_[pos_] == '\r')) ++pos_;
  }

  bool consume(std::string_view lit) {
    if (t_.substr(pos_, lit.size()) == lit) { pos_ += lit.size(); return true; }
    return false;
  }

  std::expected<Json, JsonError> value(int depth) {
    if (depth > kMaxDepth) return fail("nesting too deep");
    if (pos_ >= t_.size()) return fail("unexpected end of input");
    const char c = t_[pos_];
    if (c == '{') return object(depth);
    if (c == '[') return array(depth);
    if (c == '"') {
      auto s = string();
      if (!s) return std::unexpected(s.error());
      return Json(std::move(*s));
    }
    if (c == 't') return consume("true") ? std::expected<Json, JsonError>(Json(true)) : fail("invalid literal");
    if (c == 'f') return consume("false") ? std::expected<Json, JsonError>(Json(false)) : fail("invalid literal");
    if (c == 'n') return consume("null") ? std::expected<Json, JsonError>(Json()) : fail("invalid literal");
    if (c == '-' || (c >= '0' && c <= '9')) return number();
    return fail("unexpected character");
  }

  std::expected<Json, JsonError> number() {
    const std::size_t start = pos_;
    if (t_[pos_] == '-') ++pos_;
    if (pos_ >= t_.size()) return fail("incomplete number");
    if (t_[pos_] == '0') {
      ++pos_;
      if (pos_ < t_.size() && t_[pos_] >= '0' && t_[pos_] <= '9') return fail("leading zeros are not allowed");
    } else if (t_[pos_] >= '1' && t_[pos_] <= '9') {
      while (pos_ < t_.size() && t_[pos_] >= '0' && t_[pos_] <= '9') ++pos_;
    } else {
      return fail("invalid number");
    }
    bool is_float = false;
    if (pos_ < t_.size() && t_[pos_] == '.') {
      is_float = true;
      ++pos_;
      if (pos_ >= t_.size() || t_[pos_] < '0' || t_[pos_] > '9') return fail("digits expected after '.'");
      while (pos_ < t_.size() && t_[pos_] >= '0' && t_[pos_] <= '9') ++pos_;
    }
    if (pos_ < t_.size() && (t_[pos_] == 'e' || t_[pos_] == 'E')) {
      is_float = true;
      ++pos_;
      if (pos_ < t_.size() && (t_[pos_] == '+' || t_[pos_] == '-')) ++pos_;
      if (pos_ >= t_.size() || t_[pos_] < '0' || t_[pos_] > '9') return fail("digits expected in exponent");
      while (pos_ < t_.size() && t_[pos_] >= '0' && t_[pos_] <= '9') ++pos_;
    }
    const std::string_view text = t_.substr(start, pos_ - start);
    if (!is_float) {
      std::int64_t i = 0;
      const auto r = std::from_chars(text.data(), text.data() + text.size(), i);
      if (r.ec == std::errc() && r.ptr == text.data() + text.size()) return Json(i);
      // Out of int64 range: fall through to double (value is then no longer exact).
    }
    double d = 0.0;
    const auto r = std::from_chars(text.data(), text.data() + text.size(), d);
    if (r.ec != std::errc() || r.ptr != text.data() + text.size() || !std::isfinite(d)) {
      return fail_at(start, "number out of range");
    }
    return Json(d);
  }

  static void append_utf8(std::string& out, std::uint32_t cp) {
    if (cp < 0x80) out += static_cast<char>(cp);
    else if (cp < 0x800) { out += static_cast<char>(0xC0 | (cp >> 6)); out += static_cast<char>(0x80 | (cp & 0x3F)); }
    else if (cp < 0x10000) {
      out += static_cast<char>(0xE0 | (cp >> 12));
      out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
      out += static_cast<char>(0x80 | (cp & 0x3F));
    } else {
      out += static_cast<char>(0xF0 | (cp >> 18));
      out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
      out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
      out += static_cast<char>(0x80 | (cp & 0x3F));
    }
  }

  std::expected<std::uint32_t, JsonError> hex4() {
    if (pos_ + 4 > t_.size()) return fail("incomplete \\u escape");
    std::uint32_t v = 0;
    for (int i = 0; i < 4; ++i) {
      const char c = t_[pos_ + static_cast<std::size_t>(i)];
      v <<= 4;
      if (c >= '0' && c <= '9') v |= static_cast<std::uint32_t>(c - '0');
      else if (c >= 'a' && c <= 'f') v |= static_cast<std::uint32_t>(c - 'a' + 10);
      else if (c >= 'A' && c <= 'F') v |= static_cast<std::uint32_t>(c - 'A' + 10);
      else return fail("invalid \\u escape");
    }
    pos_ += 4;
    return v;
  }

  std::expected<std::string, JsonError> string() {
    ++pos_;  // opening quote
    std::string out;
    for (;;) {
      if (pos_ >= t_.size()) return fail("unterminated string");
      const auto c = static_cast<unsigned char>(t_[pos_]);
      if (c == '"') { ++pos_; break; }
      if (c < 0x20) return fail("control character in string");
      if (c != '\\') { out += static_cast<char>(c); ++pos_; continue; }
      ++pos_;
      if (pos_ >= t_.size()) return fail("unterminated escape");
      const char e = t_[pos_++];
      switch (e) {
        case '"': out += '"'; break;
        case '\\': out += '\\'; break;
        case '/': out += '/'; break;
        case 'b': out += '\b'; break;
        case 'f': out += '\f'; break;
        case 'n': out += '\n'; break;
        case 'r': out += '\r'; break;
        case 't': out += '\t'; break;
        case 'u': {
          auto hi = hex4();
          if (!hi) return std::unexpected(hi.error());
          std::uint32_t cp = *hi;
          if (cp >= 0xD800 && cp <= 0xDBFF) {
            if (!consume("\\u")) return fail("lone high surrogate");
            auto lo = hex4();
            if (!lo) return std::unexpected(lo.error());
            if (*lo < 0xDC00 || *lo > 0xDFFF) return fail("invalid surrogate pair");
            cp = 0x10000 + ((cp - 0xD800) << 10) + (*lo - 0xDC00);
          } else if (cp >= 0xDC00 && cp <= 0xDFFF) {
            return fail("lone low surrogate");
          }
          append_utf8(out, cp);
          break;
        }
        default: return fail("invalid escape");
      }
    }
    if (!is_valid_utf8(out)) return fail("string is not valid UTF-8");
    return out;
  }

  std::expected<Json, JsonError> array(int depth) {
    ++pos_;
    Json::Array items;
    skip_ws();
    if (pos_ < t_.size() && t_[pos_] == ']') { ++pos_; return Json(std::move(items)); }
    for (;;) {
      skip_ws();
      auto v = value(depth + 1);
      if (!v) return v;
      items.push_back(std::move(*v));
      skip_ws();
      if (pos_ >= t_.size()) return fail("unterminated array");
      if (t_[pos_] == ',') { ++pos_; continue; }
      if (t_[pos_] == ']') { ++pos_; break; }
      return fail("',' or ']' expected");
    }
    return Json(std::move(items));
  }

  std::expected<Json, JsonError> object(int depth) {
    ++pos_;
    Json::Object members;
    skip_ws();
    if (pos_ < t_.size() && t_[pos_] == '}') { ++pos_; return Json(std::move(members)); }
    for (;;) {
      skip_ws();
      if (pos_ >= t_.size() || t_[pos_] != '"') return fail("object key expected");
      const std::size_t key_pos = pos_;
      auto key = string();
      if (!key) return std::unexpected(key.error());
      for (const auto& m : members) {
        if (m.first == *key) return fail_at(key_pos, "duplicate object key '" + *key + "'");
      }
      skip_ws();
      if (pos_ >= t_.size() || t_[pos_] != ':') return fail("':' expected");
      ++pos_;
      skip_ws();
      auto v = value(depth + 1);
      if (!v) return v;
      members.emplace_back(std::move(*key), std::move(*v));
      skip_ws();
      if (pos_ >= t_.size()) return fail("unterminated object");
      if (t_[pos_] == ',') { ++pos_; continue; }
      if (t_[pos_] == '}') { ++pos_; break; }
      return fail("',' or '}' expected");
    }
    return Json(std::move(members));
  }

  std::string_view t_;
  std::size_t pos_ = 0;
};

std::expected<void, std::string> write_string(std::string& out, const std::string& s) {
  if (!is_valid_utf8(s)) return std::unexpected("string is not valid UTF-8");
  out += '"';
  for (const char ch : s) {
    const auto c = static_cast<unsigned char>(ch);
    switch (c) {
      case '"': out += "\\\""; break;
      case '\\': out += "\\\\"; break;
      case '\b': out += "\\b"; break;
      case '\f': out += "\\f"; break;
      case '\n': out += "\\n"; break;
      case '\r': out += "\\r"; break;
      case '\t': out += "\\t"; break;
      default:
        if (c < 0x20) out += std::format("\\u{:04x}", c);
        else out += ch;
    }
  }
  out += '"';
  return {};
}

std::expected<void, std::string> write(std::string& out, const Json& v, bool pretty, int level) {
  const auto nl = [&](int l) {
    if (!pretty) return;
    out += '\n';
    out.append(static_cast<std::size_t>(l) * 2, ' ');
  };
  if (v.is_null()) out += "null";
  else if (v.is_bool()) out += v.as_bool() ? "true" : "false";
  else if (v.is_int()) out += std::to_string(v.as_int());
  else if (v.is_double()) {
    if (!std::isfinite(v.as_double())) return std::unexpected("non-finite number cannot be written");
    std::string d = std::format("{}", v.as_double());
    // Keep doubles recognizable as doubles so they re-read with the same type.
    if (d.find_first_of(".eE") == std::string::npos) d += ".0";
    out += d;
  } else if (v.is_string()) {
    return write_string(out, v.as_string());
  } else if (v.is_array()) {
    const auto& a = v.as_array();
    if (a.empty()) { out += "[]"; return {}; }
    out += '[';
    for (std::size_t i = 0; i < a.size(); ++i) {
      if (i > 0) out += ',';
      nl(level + 1);
      if (auto r = write(out, a[i], pretty, level + 1); !r) return r;
    }
    nl(level);
    out += ']';
  } else {
    const auto& o = v.as_object();
    if (o.empty()) { out += "{}"; return {}; }
    out += '{';
    for (std::size_t i = 0; i < o.size(); ++i) {
      if (i > 0) out += ',';
      nl(level + 1);
      if (auto r = write_string(out, o[i].first); !r) return r;
      out += pretty ? ": " : ":";
      if (auto r = write(out, o[i].second, pretty, level + 1); !r) return r;
    }
    nl(level);
    out += '}';
  }
  return {};
}

}  // namespace

std::expected<Json, JsonError> parse_json(std::string_view text) {
  // Tolerate a UTF-8 byte order mark written by some Windows editors.
  if (text.size() >= 3 && text.substr(0, 3) == "\xEF\xBB\xBF") text.remove_prefix(3);
  return Parser(text).run();
}

std::expected<std::string, std::string> dump_json(const Json& value, bool pretty) {
  std::string out;
  if (auto r = write(out, value, pretty, 0); !r) return std::unexpected(r.error());
  if (pretty) out += '\n';
  return out;
}

}  // namespace lvce::project
