#pragma once
// Japanese consonant-vowel (kana) phonemizer for UTAU-style banks, such as a bank whose aliases
// are "か", "き", ... plus "- か" variants for the start of a phrase.
//
//  * The lyric is first tried as one alias exactly as written (so romaji banks with aliases like
//    "ka" work). Otherwise it is split into morae (kana, with romaji converted to kana).
//  * After a rest (or at the start) "- x" is preferred; for a legato note plain "x" is used.
//    Hiragana, as-written and katakana spellings are all tried.
//  * "ー" repeats the previous vowel; "+" holds the previous phoneme at the new pitch.
//  * A lyric of several morae shares the note's duration equally.
//
// STATUS: verified against synthetic banks and against the alias list of a real CV bank (Kasane
// Teto); rendering with it has not been verified yet.
#include <lvce/phonemizer/phonemizer.hpp>

namespace lvce::phonemizer {

class JapaneseCvPhonemizer final : public Phonemizer {
 public:
  [[nodiscard]] std::string_view id() const noexcept override { return "ja-cv"; }
  [[nodiscard]] PhonemizeResult phonemize(std::span<const NoteInput> notes,
                                          const voicebank::Voicebank& bank) const override;
};

}  // namespace lvce::phonemizer
