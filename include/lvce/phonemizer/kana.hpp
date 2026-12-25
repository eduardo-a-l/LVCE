#pragma once
// Kana and romaji helpers for Japanese phonemizers. All text is UTF-8. Nothing here normalizes
// full-width/half-width forms: a voicebank's aliases are matched byte-for-byte.
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace lvce::phonemizer::kana {

// Katakana -> hiragana (and the reverse); every other character is unchanged.
[[nodiscard]] std::string to_hiragana(std::string_view text);
[[nodiscard]] std::string to_katakana(std::string_view text);

// Splits a lyric into morae: one kana (a small ゃゅょぁぃぅぇぉ attaches to the kana before it, so
// "きゃ" is one mora), the long-vowel mark "ー", a sokuon "っ", or any other single character.
// White space is dropped. Invalid UTF-8 bytes each become their own "mora".
[[nodiscard]] std::vector<std::string> split_morae(std::string_view lyric);

[[nodiscard]] bool is_long_vowel_mark(std::string_view mora) noexcept;
// The small tsu, hiragana or katakana: a held consonant, heard as a short silence.
[[nodiscard]] bool is_sokuon(std::string_view mora) noexcept;

// The vowel a mora ends on, as a hiragana string ("か" -> "あ", "きゅ" -> "う"); nullopt for
// "ん", "っ", "ー" and anything that is not kana.
[[nodiscard]] std::optional<std::string> vowel_of(std::string_view mora);

// Hepburn/Kunrei-style romaji to hiragana for a whole string ("kya" -> "きゃ", "sakura" -> "さくら").
// Case-insensitive. A lone "n" (before a consonant or at the end), "nn" and "n'" give "ん"; a
// doubled consonant ("kka") or "tch" gives "っ". Returns nullopt if any part is not recognized.
[[nodiscard]] std::optional<std::string> romaji_to_kana(std::string_view romaji);

}  // namespace lvce::phonemizer::kana
