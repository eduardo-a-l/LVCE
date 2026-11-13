#include <lvce/core/model.hpp>

namespace lvce::core {

// ---- EventIdentity ---------------------------------------------------------------------------

EventIdentity EventIdentity::from_source(SyntaxNodeId node, std::vector<std::uint32_t> path) {
  EventIdentity id;
  id.node = node;
  id.path = std::move(path);
  return id;
}

std::expected<EventIdentity, std::string> EventIdentity::named(std::string name) {
  if (name.empty()) return std::unexpected("event name must not be empty");
  if (name.front() == '~') return std::unexpected("event names starting with '~' are reserved");
  EventIdentity id;
  id.name = std::move(name);
  return id;
}

EventIdentity EventIdentity::manual(std::uint64_t serial) {
  EventIdentity id;
  id.name = "~manual/" + std::to_string(serial);
  return id;
}

std::string EventIdentity::describe() const {
  if (name) return "'" + *name + "'";
  std::string s = "node " + std::to_string(node.value) + " [";
  for (std::size_t i = 0; i < path.size(); ++i) {
    if (i > 0) s += ',';
    s += std::to_string(path[i]);
  }
  return s + "]";
}

// ---- Index and validation --------------------------------------------------------------------

IdentityIndex build_identity_index(const Project& project) {
  IdentityIndex index;
  for (std::size_t t = 0; t < project.tracks.size(); ++t) {
    for (std::size_t p = 0; p < project.tracks[t].parts.size(); ++p) {
      const auto& notes = project.tracks[t].parts[p].notes;
      for (std::size_t n = 0; n < notes.size(); ++n) {
        index[notes[n].identity].push_back({t, p, n});
      }
    }
  }
  return index;
}

const Note& note_at(const Project& project, const NoteRef& r) {
  return project.tracks[r.track].parts[r.part].notes[r.note];
}

namespace {

Note& note_at(Project& project, const NoteRef& r) {
  return project.tracks[r.track].parts[r.part].notes[r.note];
}

bool valid_midi(int m) { return m >= 0 && m <= 127; }

}  // namespace

std::vector<ModelDiagnostic> validate(const Project& project) {
  std::vector<ModelDiagnostic> out;
  for (const auto& track : project.tracks) {
    for (const auto& part : track.parts) {
      for (const auto& n : part.notes) {
        if (n.duration.value <= 0) {
          out.push_back({ModelDiagnostic::Kind::InvalidNote, n.identity, "note duration must be positive"});
        }
        if (!valid_midi(n.midi_note)) {
          out.push_back({ModelDiagnostic::Kind::InvalidNote, n.identity, "MIDI note out of range 0..127"});
        }
      }
    }
  }
  for (const auto& [id, refs] : build_identity_index(project)) {
    if (refs.size() > 1) {
      out.push_back({ModelDiagnostic::Kind::AmbiguousIdentity, id,
                     std::to_string(refs.size()) + " events share identity " + id.describe()});
    }
  }
  return out;
}

// ---- Overrides -------------------------------------------------------------------------------

namespace {

// Returns an error message if applying `o` to `n` would produce an invalid note.
std::optional<std::string> check_override(const Note& n, const NoteOverride& o) {
  const Ticks duration = o.duration.value_or(n.duration);
  const int midi = o.midi_note.value_or(n.midi_note);
  if (duration.value <= 0) return "override would make the duration non-positive";
  if (!valid_midi(midi)) return "override would put the MIDI note outside 0..127";
  return std::nullopt;
}

void apply_to(Note& n, const NoteOverride& o) {
  if (o.start) n.start = *o.start;
  if (o.duration) n.duration = *o.duration;
  if (o.midi_note) n.midi_note = *o.midi_note;
  if (o.lyric) n.lyric = *o.lyric;
}

}  // namespace

ApplyResult apply_overrides(const Project& project, const OverrideSet& overrides) {
  ApplyResult result{project, {}};
  const auto index = build_identity_index(project);
  for (const auto& [id, ov] : overrides) {
    const auto it = index.find(id);
    if (it == index.end()) {
      result.diagnostics.push_back({ModelDiagnostic::Kind::OrphanedOverride, id,
                                    "no event matches the override target " + id.describe()});
      continue;
    }
    if (it->second.size() > 1) {
      result.diagnostics.push_back({ModelDiagnostic::Kind::AmbiguousIdentity, id,
                                    "override target " + id.describe() + " matches " +
                                        std::to_string(it->second.size()) + " events; not applied"});
      continue;
    }
    Note& n = note_at(result.project, it->second.front());
    if (const auto err = check_override(n, ov)) {
      result.diagnostics.push_back({ModelDiagnostic::Kind::InvalidOverride, id, *err});
      continue;
    }
    apply_to(n, ov);
  }
  return result;
}

// ---- Materialization ---------------------------------------------------------------------------

std::expected<EventIdentity, std::string> materialize(Project& project, OverrideSet& overrides,
                                                      const EventIdentity& target) {
  const auto index = build_identity_index(project);
  const auto it = index.find(target);
  if (it == index.end()) return std::unexpected("no event matches " + target.describe());
  if (it->second.size() > 1) return std::unexpected("identity " + target.describe() + " is ambiguous");

  Note& n = note_at(project, it->second.front());
  if (n.provenance.origin != Provenance::Origin::Generated) {
    return std::unexpected("event " + target.describe() + " is not generated; nothing to materialize");
  }
  const auto ov = overrides.find(target);
  if (ov != overrides.end()) {
    if (const auto err = check_override(n, ov->second)) return std::unexpected(*err);
    apply_to(n, ov->second);
    overrides.erase(ov);
  }
  n.provenance.origin = Provenance::Origin::Materialized;
  n.provenance.materialized_from = target;
  n.identity = project.allocate_manual_identity();
  return n.identity;
}

}  // namespace lvce::core
