#include <lvce/phonemizer/phonemizer.hpp>

#include <algorithm>

#include "japanese_cv.hpp"

namespace lvce::phonemizer {

std::string_view module_name() noexcept { return "phonemizer"; }

std::vector<NoteInput> collect_notes(const core::Track& track) {
  std::vector<NoteInput> out;
  for (const auto& part : track.parts) {
    for (const auto& n : part.notes) {
      out.push_back(NoteInput{n.identity, part.absolute_start(n), n.duration, n.midi_note, n.lyric, n.phonetic_hint, n.vibrato, n.expression});
    }
  }
  std::stable_sort(out.begin(), out.end(), [](const NoteInput& a, const NoteInput& b) { return a.start < b.start; });
  return out;
}

std::unique_ptr<Phonemizer> make_phonemizer(std::string_view id) {
  if (id == "ja-cv") return std::make_unique<JapaneseCvPhonemizer>();
  return nullptr;
}

std::vector<std::string_view> phonemizer_ids() { return {"ja-cv"}; }

}  // namespace lvce::phonemizer
