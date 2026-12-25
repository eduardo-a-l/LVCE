#include <lvce/phonemizer/kana.hpp>

#include <array>
#include <cstdint>
#include <unordered_map>

namespace lvce::phonemizer::kana {
namespace {

struct Decoded {
  char32_t cp = 0;
  std::size_t length = 1;
  bool valid = false;
};

Decoded decode(std::string_view s, std::size_t i) {
  const auto b0 = static_cast<std::uint32_t>(static_cast<unsigned char>(s[i]));
  if (b0 < 0x80U) return {static_cast<char32_t>(b0), 1, true};
  auto cont = [&](std::size_t k) -> std::int32_t {
    if (i + k >= s.size()) return -1;
    const auto b = static_cast<std::uint32_t>(static_cast<unsigned char>(s[i + k]));
    return (b & 0xC0U) == 0x80U ? static_cast<std::int32_t>(b & 0x3FU) : -1;
  };
  if (b0 >= 0xC2U && b0 <= 0xDFU) {
    const auto c1 = cont(1);
    if (c1 < 0) return {};
    return {static_cast<char32_t>(((b0 & 0x1FU) << 6) | static_cast<std::uint32_t>(c1)), 2, true};
  }
  if (b0 >= 0xE0U && b0 <= 0xEFU) {
    const auto c1 = cont(1);
    const auto c2 = cont(2);
    if (c1 < 0 || c2 < 0) return {};
    const std::uint32_t cp = ((b0 & 0x0FU) << 12) | (static_cast<std::uint32_t>(c1) << 6) | static_cast<std::uint32_t>(c2);
    if (cp < 0x800U || (cp >= 0xD800U && cp <= 0xDFFFU)) return {};
    return {static_cast<char32_t>(cp), 3, true};
  }
  if (b0 >= 0xF0U && b0 <= 0xF4U) {
    const auto c1 = cont(1);
    const auto c2 = cont(2);
    const auto c3 = cont(3);
    if (c1 < 0 || c2 < 0 || c3 < 0) return {};
    const std::uint32_t cp = ((b0 & 0x07U) << 18) | (static_cast<std::uint32_t>(c1) << 12) |
                             (static_cast<std::uint32_t>(c2) << 6) | static_cast<std::uint32_t>(c3);
    if (cp < 0x10000U || cp > 0x10FFFFU) return {};
    return {static_cast<char32_t>(cp), 4, true};
  }
  return {};
}

void append(std::string& out, char32_t cp) {
  const auto v = static_cast<std::uint32_t>(cp);
  if (v < 0x80U) {
    out.push_back(static_cast<char>(v));
  } else if (v < 0x800U) {
    out.push_back(static_cast<char>(0xC0U | (v >> 6)));
    out.push_back(static_cast<char>(0x80U | (v & 0x3FU)));
  } else if (v < 0x10000U) {
    out.push_back(static_cast<char>(0xE0U | (v >> 12)));
    out.push_back(static_cast<char>(0x80U | ((v >> 6) & 0x3FU)));
    out.push_back(static_cast<char>(0x80U | (v & 0x3FU)));
  } else {
    out.push_back(static_cast<char>(0xF0U | (v >> 18)));
    out.push_back(static_cast<char>(0x80U | ((v >> 12) & 0x3FU)));
    out.push_back(static_cast<char>(0x80U | ((v >> 6) & 0x3FU)));
    out.push_back(static_cast<char>(0x80U | (v & 0x3FU)));
  }
}

struct Cp {
  char32_t cp;
  bool valid;
};
std::vector<Cp> code_points(std::string_view s) {
  std::vector<Cp> out;
  for (std::size_t i = 0; i < s.size();) {
    const Decoded d = decode(s, i);
    out.push_back({d.valid ? d.cp : static_cast<char32_t>(static_cast<unsigned char>(s[i])), d.valid});
    i += d.length;
  }
  return out;
}

char32_t hira(char32_t c) { return (c >= 0x30A1 && c <= 0x30F6) ? static_cast<char32_t>(c - 0x60) : c; }
char32_t kata(char32_t c) { return (c >= 0x3041 && c <= 0x3096) ? static_cast<char32_t>(c + 0x60) : c; }

bool is_small(char32_t c) {
  switch (hira(c)) {
    case U'ぁ': case U'ぃ': case U'ぅ': case U'ぇ': case U'ぉ': case U'ゃ': case U'ゅ': case U'ょ': case U'ゎ':
      return true;
    default:
      return false;
  }
}

bool is_space(char32_t c) { return c == U' ' || c == U'\t' || c == U'\n' || c == U'\r' || c == 0x3000 || c == 0xA0; }

std::string encode(const std::vector<Cp>& cps, std::size_t from, std::size_t to) {
  std::string out;
  for (std::size_t i = from; i < to; ++i) {
    if (cps[i].valid) append(out, cps[i].cp);
    else out.push_back(static_cast<char>(cps[i].cp));
  }
  return out;
}

}  // namespace

std::string to_hiragana(std::string_view text) {
  std::string out;
  for (const auto& c : code_points(text)) {
    if (c.valid) append(out, hira(c.cp));
    else out.push_back(static_cast<char>(c.cp));
  }
  return out;
}

std::string to_katakana(std::string_view text) {
  std::string out;
  for (const auto& c : code_points(text)) {
    if (c.valid) append(out, kata(c.cp));
    else out.push_back(static_cast<char>(c.cp));
  }
  return out;
}

bool is_long_vowel_mark(std::string_view mora) noexcept { return mora == "ー"; }

bool is_sokuon(std::string_view mora) noexcept { return mora == "っ" || mora == "ッ"; }

std::vector<std::string> split_morae(std::string_view lyric) {
  const auto cps = code_points(lyric);
  std::vector<std::string> out;
  std::size_t i = 0;
  while (i < cps.size()) {
    if (cps[i].valid && is_space(cps[i].cp)) {
      ++i;
      continue;
    }
    std::size_t j = i + 1;
    const bool kana_base = cps[i].valid && hira(cps[i].cp) >= U'ぁ' && hira(cps[i].cp) <= U'ゖ' && cps[i].cp != U'っ' && cps[i].cp != U'ッ' &&
                           !is_small(cps[i].cp);
    if (kana_base && j < cps.size() && cps[j].valid && is_small(cps[j].cp)) ++j;  // きゃ is one mora
    out.push_back(encode(cps, i, j));
    i = j;
  }
  return out;
}

std::optional<std::string> vowel_of(std::string_view mora) {
  const auto cps = code_points(mora);
  if (cps.empty() || !cps.back().valid) return std::nullopt;
  const char32_t last = hira(cps.back().cp);
  char32_t v = 0;
  switch (last) {
    case U'ぁ': case U'ゃ': v = U'あ'; break;
    case U'ぃ': v = U'い'; break;
    case U'ぅ': case U'ゅ': v = U'う'; break;
    case U'ぇ': v = U'え'; break;
    case U'ぉ': case U'ょ': v = U'お'; break;
    default: {
      constexpr std::u32string_view a = U"あかがさざただなはばぱまやらわ";
      constexpr std::u32string_view i = U"いきぎしじちぢにひびぴみり";
      constexpr std::u32string_view u = U"うくぐすずつづぬふぶぷむゆるゔ";
      constexpr std::u32string_view e = U"えけげせぜてでねへべぺめれ";
      constexpr std::u32string_view o = U"おこごそぞとどのほぼぽもよろを";
      if (a.find(last) != a.npos) v = U'あ';
      else if (i.find(last) != i.npos) v = U'い';
      else if (u.find(last) != u.npos) v = U'う';
      else if (e.find(last) != e.npos) v = U'え';
      else if (o.find(last) != o.npos) v = U'お';
      else return std::nullopt;
    }
  }
  std::string out;
  append(out, v);
  return out;
}

namespace {

const std::unordered_map<std::string_view, std::string_view>& romaji_table() {
  static const std::unordered_map<std::string_view, std::string_view> table = {
      {"a", "あ"}, {"i", "い"}, {"u", "う"}, {"e", "え"}, {"o", "お"},
      {"ka", "か"}, {"ki", "き"}, {"ku", "く"}, {"ke", "け"}, {"ko", "こ"},
      {"kya", "きゃ"}, {"kyu", "きゅ"}, {"kyo", "きょ"}, {"kye", "きぇ"}, {"kyi", "きぃ"},
      {"ga", "が"}, {"gi", "ぎ"}, {"gu", "ぐ"}, {"ge", "げ"}, {"go", "ご"},
      {"gya", "ぎゃ"}, {"gyu", "ぎゅ"}, {"gyo", "ぎょ"}, {"gye", "ぎぇ"},
      {"sa", "さ"}, {"si", "し"}, {"shi", "し"}, {"su", "す"}, {"se", "せ"}, {"so", "そ"},
      {"sha", "しゃ"}, {"shu", "しゅ"}, {"sho", "しょ"}, {"she", "しぇ"},
      {"sya", "しゃ"}, {"syu", "しゅ"}, {"syo", "しょ"}, {"sye", "しぇ"},
      {"za", "ざ"}, {"zi", "じ"}, {"ji", "じ"}, {"zu", "ず"}, {"ze", "ぜ"}, {"zo", "ぞ"},
      {"ja", "じゃ"}, {"ju", "じゅ"}, {"jo", "じょ"}, {"je", "じぇ"},
      {"jya", "じゃ"}, {"jyu", "じゅ"}, {"jyo", "じょ"}, {"zya", "じゃ"}, {"zyu", "じゅ"}, {"zyo", "じょ"},
      {"ta", "た"}, {"ti", "ち"}, {"chi", "ち"}, {"tu", "つ"}, {"tsu", "つ"}, {"te", "て"}, {"to", "と"},
      {"cha", "ちゃ"}, {"chu", "ちゅ"}, {"cho", "ちょ"}, {"che", "ちぇ"},
      {"tya", "ちゃ"}, {"tyu", "ちゅ"}, {"tyo", "ちょ"},
      {"tsa", "つぁ"}, {"tsi", "つぃ"}, {"tse", "つぇ"}, {"tso", "つぉ"}, {"thi", "てぃ"}, {"thu", "てゅ"},
      {"da", "だ"}, {"di", "ぢ"}, {"du", "づ"}, {"de", "で"}, {"do", "ど"},
      {"dya", "ぢゃ"}, {"dyu", "ぢゅ"}, {"dyo", "ぢょ"}, {"dhi", "でぃ"}, {"dhu", "でゅ"},
      {"na", "な"}, {"ni", "に"}, {"nu", "ぬ"}, {"ne", "ね"}, {"no", "の"},
      {"nya", "にゃ"}, {"nyu", "にゅ"}, {"nyo", "にょ"}, {"nye", "にぇ"},
      {"ha", "は"}, {"hi", "ひ"}, {"hu", "ふ"}, {"fu", "ふ"}, {"he", "へ"}, {"ho", "ほ"},
      {"hya", "ひゃ"}, {"hyu", "ひゅ"}, {"hyo", "ひょ"}, {"hye", "ひぇ"},
      {"fa", "ふぁ"}, {"fi", "ふぃ"}, {"fe", "ふぇ"}, {"fo", "ふぉ"},
      {"ba", "ば"}, {"bi", "び"}, {"bu", "ぶ"}, {"be", "べ"}, {"bo", "ぼ"},
      {"bya", "びゃ"}, {"byu", "びゅ"}, {"byo", "びょ"}, {"bye", "びぇ"},
      {"pa", "ぱ"}, {"pi", "ぴ"}, {"pu", "ぷ"}, {"pe", "ぺ"}, {"po", "ぽ"},
      {"pya", "ぴゃ"}, {"pyu", "ぴゅ"}, {"pyo", "ぴょ"}, {"pye", "ぴぇ"},
      {"ma", "ま"}, {"mi", "み"}, {"mu", "む"}, {"me", "め"}, {"mo", "も"},
      {"mya", "みゃ"}, {"myu", "みゅ"}, {"myo", "みょ"}, {"mye", "みぇ"},
      {"ya", "や"}, {"yu", "ゆ"}, {"yo", "よ"}, {"ye", "いぇ"},
      {"ra", "ら"}, {"ri", "り"}, {"ru", "る"}, {"re", "れ"}, {"ro", "ろ"},
      {"rya", "りゃ"}, {"ryu", "りゅ"}, {"ryo", "りょ"}, {"rye", "りぇ"},
      {"wa", "わ"}, {"wi", "うぃ"}, {"wu", "う"}, {"we", "うぇ"}, {"wo", "を"},
      {"va", "ゔぁ"}, {"vi", "ゔぃ"}, {"vu", "ゔ"}, {"ve", "ゔぇ"}, {"vo", "ゔぉ"},
  };
  return table;
}

bool is_vowel_letter(char c) { return c == 'a' || c == 'i' || c == 'u' || c == 'e' || c == 'o'; }

}  // namespace

std::optional<std::string> romaji_to_kana(std::string_view romaji) {
  std::string s;
  for (const char c : romaji) {
    if (c >= 'A' && c <= 'Z') s.push_back(static_cast<char>(c - 'A' + 'a'));
    else if ((c >= 'a' && c <= 'z') || c == '\'') s.push_back(c);
    else return std::nullopt;
  }
  if (s.empty()) return std::nullopt;
  const auto& table = romaji_table();
  std::string out;
  std::size_t i = 0;
  while (i < s.size()) {
    bool matched = false;
    for (std::size_t len = 3; len >= 1 && !matched; --len) {
      if (i + len > s.size()) continue;
      const auto it = table.find(std::string_view(s).substr(i, len));
      if (it != table.end()) {
        out += it->second;
        i += len;
        matched = true;
      }
    }
    if (matched) continue;
    // A doubled consonant ("kka") or "tch" is a sokuon; what follows must still be a syllable.
    const bool consonant = s[i] != 'n' && s[i] != '\'' && !is_vowel_letter(s[i]);
    if (consonant && ((i + 1 < s.size() && s[i + 1] == s[i]) || std::string_view(s).substr(i, 3) == "tch")) {
      out += "っ";
      i += 1;
      continue;
    }
    if (s[i] == 'n') {  // a lone n, "nn" or "n'" is ん
      if (i + 1 < s.size() && s[i + 1] == '\'') {
        out += "ん";
        i += 2;
      } else if (i + 1 < s.size() && s[i + 1] == 'n' && !(i + 2 < s.size() && (is_vowel_letter(s[i + 2]) || s[i + 2] == 'y'))) {
        out += "ん";
        i += 2;
      } else {
        out += "ん";
        i += 1;
      }
      continue;
    }
    return std::nullopt;
  }
  return out;
}

}  // namespace lvce::phonemizer::kana
