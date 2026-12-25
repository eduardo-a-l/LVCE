#pragma once
// Phonemization layer (spec 3.3, 12): turns lyrics into phoneme events that resolve against a
// voicebank. Phonemizers are replaceable behind the Phonemizer interface; nothing in the Musical
// Core depends on them.
//
// Phoneme events are DERIVED data, not part of the saved project: they are recomputed from the
// notes (lyric, or the note's phonetic_hint when present) and the voicebank. The user's manual
// correction of a note's pronunciation is therefore its phonetic_hint, which overrides the lyric
// without destroying it (spec 12.3).
//
// Times here are the nominal musical span of each phoneme. Acoustic onset (preutterance, overlap)
// and render deadlines are NOT computed here; they belong to render planning (spec 13).
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <lvce/core/model.hpp>
#include <lvce/voicebank/loader.hpp>

namespace lvce::phonemizer {

// What a phonemizer sees of a note. `start` is ABSOLUTE (project time), unlike core::Note::start,
// so neighbouring notes in different parts of a track can be compared.
struct NoteInput {
  core::EventIdentity identity;
  core::Ticks start;
  core::Ticks duration;
  int midi_note = 60;
  std::string lyric;
  std::optional<std::string> phonetic_hint;  // overrides the lyric when present
  std::optional<core::Vibrato> vibrato;
  core::Expression expression;
};

struct PhonemeEvent {
  core::EventIdentity note;  // the note this phoneme belongs to
  std::uint32_t index = 0;   // position within the note; (note, index) is unique
  // The abstract unit shown in the Phoneme Editor, e.g. "か" (also for romaji input "ka").
  std::string symbol;
  // The voicebank alias to render, exactly as it appears in oto.ini (prefix/suffix from
  // prefix.map applied). Empty if the symbol could not be resolved (nothing will be rendered).
  std::string alias;
  // The matching oto entry (the first, if several sub-banks share the alias). It indexes into the
  // Voicebank passed to phonemize(), so it is valid only while that voicebank is alive.
  std::optional<voicebank::AliasRef> entry;
  int midi_note = 60;    // the note's pitch (a continuation takes the new note's pitch)
  std::optional<core::Vibrato> vibrato;  // the note's, passed on to render planning
  core::Expression expression;           // likewise
  core::Ticks start;     // nominal onset, absolute
  core::Ticks duration;  // until the next phoneme of the note, or the end of the note
  bool phrase_start = false;  // the phoneme follows silence (a "- x" style alias was preferred)
  bool continuation = false;  // a "+" note: the previous phoneme held at this note's pitch

  [[nodiscard]] bool resolved() const noexcept { return !alias.empty(); }
};

struct PhonemeDiagnostic {
  enum class Severity { Note, Warning };
  Severity severity = Severity::Warning;
  std::string code;  // e.g. "phonemizer.alias-not-found"
  std::string message;
  core::EventIdentity note;
};

struct PhonemizeResult {
  std::vector<PhonemeEvent> events;  // ordered by start, then index
  std::vector<PhonemeDiagnostic> diagnostics;
};

class Phonemizer {
 public:
  virtual ~Phonemizer() = default;
  [[nodiscard]] virtual std::string_view id() const noexcept = 0;
  // `notes` is one monophonic line (a track); it is processed in order of start time. Neighbouring
  // notes matter (legato versus after a rest). Never throws: problems become diagnostics, and a
  // phoneme that cannot be resolved is still returned, with an empty alias.
  [[nodiscard]] virtual PhonemizeResult phonemize(std::span<const NoteInput> notes,
                                                  const voicebank::Voicebank& bank) const = 0;
};

// Flattens a track's parts into absolute-time inputs, in time order.
[[nodiscard]] std::vector<NoteInput> collect_notes(const core::Track& track);

// Phonemizers by id ("ja-cv"); nullptr for an unknown id.
[[nodiscard]] std::unique_ptr<Phonemizer> make_phonemizer(std::string_view id);
[[nodiscard]] std::vector<std::string_view> phonemizer_ids();

[[nodiscard]] std::string_view module_name() noexcept;

}  // namespace lvce::phonemizer
