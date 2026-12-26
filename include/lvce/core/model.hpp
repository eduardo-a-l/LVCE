#pragma once
// Musical Core data model (spec 5, 9): project, tracks, parts, notes, stable event identity,
// source provenance, non-destructive overrides and materialization.
//
// Independent of the UI, the language implementation and any synthesis backend. Phoneme events,
// expression lanes, render jobs and serialization are separate follow-up work.
#include <cstdint>
#include <expected>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include <lvce/core/time.hpp>

namespace lvce::core {

// Identity of a syntax node in the source program. Zero means "none".
struct SyntaxNodeId {
  std::uint64_t value = 0;
  constexpr auto operator<=>(const SyntaxNodeId&) const = default;
};

// Persistent identity of a musical event. It does NOT depend on the event's position in a list:
// reordering or inserting events must not move an override onto an unrelated event. Compared
// structurally (no hashing), so two different identities can never collide.
//
//  * source-derived: the originating syntax node plus the generation path inside it (for
//    example loop iteration indices);
//  * explicit: a user-chosen name, for constructs where long-term identity matters;
//  * manual: allocated by the project for events created without source (names starting with
//    '~' are reserved for these).
struct EventIdentity {
  SyntaxNodeId node;
  std::vector<std::uint32_t> path;
  std::optional<std::string> name;

  [[nodiscard]] static EventIdentity from_source(SyntaxNodeId node, std::vector<std::uint32_t> path = {});
  // Fails for empty names and names starting with '~'.
  [[nodiscard]] static std::expected<EventIdentity, std::string> named(std::string name);
  [[nodiscard]] static EventIdentity manual(std::uint64_t serial);

  [[nodiscard]] std::string describe() const;  // for diagnostics
  auto operator<=>(const EventIdentity&) const = default;
};

struct SourceLocation {
  std::string file;  // project-relative, UTF-8; empty if unknown
  std::uint32_t line = 0;    // 1-based, 0 if unknown
  std::uint32_t column = 0;  // 1-based, 0 if unknown
  bool operator==(const SourceLocation&) const = default;
};

// Where an event came from (spec 5.1). The generation context (loop indices, etc.) lives in
// the event's identity; provenance carries the descriptive and navigational information.
struct Provenance {
  enum class Origin {
    Authored,      // written explicitly in source
    Generated,     // produced by a loop, function or pattern
    Materialized,  // generated, then baked into an independent event
    Manual         // created in a visual editor, no source
  };
  Origin origin = Origin::Authored;
  SourceLocation location;
  std::optional<std::string> generator;  // function, pattern or loop responsible
  std::optional<EventIdentity> materialized_from;
  bool operator==(const Provenance&) const = default;
};

// Periodic pitch variation of a note.
struct Vibrato {
  double depth_cents = 35.0;  // peak deviation
  double rate_hz = 5.5;
  double delay_s = 0.25;  // held straight this long first (at most half the note)
  bool operator==(const Vibrato&) const = default;
};

// Per-note synthesis settings. Unset means the renderer's default.
struct Expression {
  std::optional<double> volume;      // 0..200, 100 = unchanged
  std::optional<double> velocity;    // consonant velocity 0..200, 100 = as recorded; higher is shorter
  std::optional<std::string> flags;  // resampler flags; replaces the global ones
  std::optional<double> pan{};       // -100 (left) .. 100 (right), 0 = centre
  bool operator==(const Expression&) const = default;
};

struct Note {
  EventIdentity identity;
  Provenance provenance;
  Ticks start;     // relative to the start of the containing part
  Ticks duration;  // must be positive
  int midi_note = 60;
  std::string lyric;
  std::optional<std::string> phonetic_hint;
  std::optional<Vibrato> vibrato;
  Expression expression;
};

// A section of musical material placed on a track.
struct Part {
  std::string name;
  Ticks start;  // position in the project
  Ticks duration;
  std::vector<Note> notes;
  [[nodiscard]] Ticks absolute_start(const Note& n) const noexcept { return start + n.start; }
};

struct Track {
  std::string name;
  std::optional<std::string> voicebank_id;  // reference, never a copy of the voicebank
  std::vector<Part> parts;
};

struct Project {
  std::string name;
  TempoMap tempo;
  TimeSignatureMap meter;
  std::vector<Track> tracks;
  std::uint64_t next_manual_serial = 1;

  [[nodiscard]] EventIdentity allocate_manual_identity() { return EventIdentity::manual(next_manual_serial++); }
};

// ---- Identity lookup and validation ---------------------------------------------------------

struct NoteRef {
  std::size_t track = 0, part = 0, note = 0;
  bool operator==(const NoteRef&) const = default;
};
using IdentityIndex = std::map<EventIdentity, std::vector<NoteRef>>;
[[nodiscard]] IdentityIndex build_identity_index(const Project& project);
[[nodiscard]] const Note& note_at(const Project& project, const NoteRef& ref);

struct ModelDiagnostic {
  enum class Kind { OrphanedOverride, AmbiguousIdentity, InvalidOverride, InvalidNote };
  Kind kind = Kind::InvalidNote;
  EventIdentity target;
  std::string message;
};

// Structural checks: positive durations, MIDI range, duplicate identities.
[[nodiscard]] std::vector<ModelDiagnostic> validate(const Project& project);

// ---- Non-destructive overrides (spec 5.3) ----------------------------------------------------

struct NoteOverride {
  std::optional<Ticks> start;
  std::optional<Ticks> duration;
  std::optional<int> midi_note;
  std::optional<std::string> lyric;
};
using OverrideSet = std::map<EventIdentity, NoteOverride>;

struct ApplyResult {
  Project project;  // the evaluated project with valid overrides applied
  std::vector<ModelDiagnostic> diagnostics;
};

// Applies overrides to a copy; the input project is never modified. An override whose target is
// missing (orphaned), matches several events (ambiguous), or would make an invalid note is NOT
// applied and is reported, rather than attached to the wrong event.
[[nodiscard]] ApplyResult apply_overrides(const Project& project, const OverrideSet& overrides);

// ---- Materialization / baking (spec 5.4) -----------------------------------------------------

// Turns one generated note into an independent event: its override (if any) is baked in and
// removed from `overrides`, it receives a fresh manual identity, and the original identity is
// kept in provenance.materialized_from. Fails, changing nothing, if the note is missing,
// ambiguous, not generated, or the baked result would be invalid. Returns the new identity.
[[nodiscard]] std::expected<EventIdentity, std::string> materialize(Project& project,
                                                                    OverrideSet& overrides,
                                                                    const EventIdentity& target);

}  // namespace lvce::core
