#include <catch2/catch_test_macros.hpp>
#include <lvce/core/model.hpp>

using namespace lvce::core;
using Origin = Provenance::Origin;
using Kind = ModelDiagnostic::Kind;

namespace {

constexpr SyntaxNodeId kLoop{42};

// A note produced by iteration `i` of a loop at node 42, with a lyric naming the iteration.
Note loop_note(std::uint32_t i) {
  Note n;
  n.identity = EventIdentity::from_source(kLoop, {i});
  n.provenance.origin = Origin::Generated;
  n.provenance.location = {"song.lvce", 3, 5};
  n.provenance.generator = "for i in 0..4";
  n.start = Ticks{static_cast<std::int64_t>(i) * 480};
  n.duration = Ticks{480};
  n.midi_note = 60 + static_cast<int>(i);
  n.lyric = "la" + std::to_string(i);
  return n;
}

Project project_with(std::vector<Note> notes) {
  Project p;
  p.name = "test";
  Part part;
  part.name = "verse";
  part.start = Ticks{1920};
  part.duration = Ticks{1920};
  part.notes = std::move(notes);
  Track t;
  t.name = "vocal";
  t.parts.push_back(std::move(part));
  p.tracks.push_back(std::move(t));
  return p;
}

NoteOverride make_override(std::optional<int> midi = {}, std::optional<std::string> lyric = {},
                           std::optional<Ticks> duration = {}) {
  NoteOverride o;
  o.midi_note = midi;
  o.lyric = std::move(lyric);
  o.duration = duration;
  return o;
}

Note find(const Project& p, const EventIdentity& id) {
  const auto idx = build_identity_index(p);
  return note_at(p, idx.at(id).front());
}

}  // namespace

TEST_CASE("event identity: structural equality and ordering", "[model]") {
  const auto a = EventIdentity::from_source(kLoop, {1});
  CHECK(a == EventIdentity::from_source(kLoop, {1}));
  CHECK(a != EventIdentity::from_source(kLoop, {2}));
  CHECK(a != EventIdentity::from_source(SyntaxNodeId{43}, {1}));
  CHECK(a != EventIdentity::from_source(kLoop, {1, 0}));  // nested iteration differs
  CHECK(EventIdentity::from_source(kLoop, {1}) < EventIdentity::from_source(kLoop, {2}));
}

TEST_CASE("event identity: explicit and manual names", "[model]") {
  const auto chorus = EventIdentity::named("chorus-hook");
  REQUIRE(chorus.has_value());
  CHECK(chorus->describe() == "'chorus-hook'");
  CHECK_FALSE(EventIdentity::named("").has_value());
  CHECK_FALSE(EventIdentity::named("~manual/1").has_value());  // reserved
  CHECK(EventIdentity::manual(1) != EventIdentity::manual(2));
  CHECK(EventIdentity::manual(1) == EventIdentity::manual(1));
  CHECK(EventIdentity::from_source(kLoop, {1, 2}).describe() == "node 42 [1,2]");
}

TEST_CASE("project allocates distinct manual identities", "[model]") {
  Project p;
  CHECK(p.allocate_manual_identity() != p.allocate_manual_identity());
}

TEST_CASE("identity index locates events by identity, not position", "[model]") {
  const auto p = project_with({loop_note(0), loop_note(1), loop_note(2)});
  const auto idx = build_identity_index(p);
  REQUIRE(idx.size() == 3);
  const auto ref = idx.at(EventIdentity::from_source(kLoop, {2})).front();
  CHECK(ref == NoteRef{0, 0, 2});
  CHECK(note_at(p, ref).lyric == "la2");
}

TEST_CASE("part-relative start converts to project time", "[model]") {
  const auto p = project_with({loop_note(1)});
  const auto& part = p.tracks[0].parts[0];
  CHECK(part.absolute_start(part.notes[0]).value == 1920 + 480);
}

TEST_CASE("overrides change one generated event and leave the rest and the input untouched", "[model]") {
  const auto p = project_with({loop_note(0), loop_note(1), loop_note(2)});
  OverrideSet ov;
  ov[EventIdentity::from_source(kLoop, {1})] = make_override(72, "hey");

  const auto r = apply_overrides(p, ov);
  CHECK(r.diagnostics.empty());
  const auto changed = find(r.project, EventIdentity::from_source(kLoop, {1}));
  CHECK(changed.midi_note == 72);
  CHECK(changed.lyric == "hey");
  CHECK(changed.duration.value == 480);  // unspecified fields keep their value
  CHECK(find(r.project, EventIdentity::from_source(kLoop, {0})).midi_note == 60);
  CHECK(find(r.project, EventIdentity::from_source(kLoop, {2})).lyric == "la2");
  // Non-destructive: the evaluated input is unchanged.
  CHECK(find(p, EventIdentity::from_source(kLoop, {1})).midi_note == 61);
}

TEST_CASE("an override follows its event when generated order changes", "[model]") {
  OverrideSet ov;
  ov[EventIdentity::from_source(kLoop, {1})] = make_override(80);

  const auto before = apply_overrides(project_with({loop_note(0), loop_note(1), loop_note(2)}), ov);
  const auto after = apply_overrides(project_with({loop_note(2), loop_note(0), loop_note(1)}), ov);

  CHECK(before.diagnostics.empty());
  CHECK(after.diagnostics.empty());
  // Position 1 now holds iteration 0; the override must still land on iteration 1 (lyric "la1").
  const auto& moved = after.project.tracks[0].parts[0].notes;
  CHECK(moved[0].lyric == "la2");
  CHECK(moved[0].midi_note == 62);
  CHECK(moved[1].lyric == "la0");
  CHECK(moved[1].midi_note == 60);
  CHECK(moved[2].lyric == "la1");
  CHECK(moved[2].midi_note == 80);
}

TEST_CASE("an orphaned override is reported, not attached elsewhere", "[model]") {
  const auto p = project_with({loop_note(0), loop_note(1)});
  OverrideSet ov;
  ov[EventIdentity::from_source(kLoop, {9})] = make_override(80);
  const auto r = apply_overrides(p, ov);
  REQUIRE(r.diagnostics.size() == 1);
  CHECK(r.diagnostics[0].kind == Kind::OrphanedOverride);
  CHECK(r.project.tracks[0].parts[0].notes[0].midi_note == 60);
  CHECK(r.project.tracks[0].parts[0].notes[1].midi_note == 61);
}

TEST_CASE("an ambiguous identity blocks the override and is reported", "[model]") {
  auto dup = loop_note(1);
  const auto p = project_with({loop_note(1), dup});
  OverrideSet ov;
  ov[EventIdentity::from_source(kLoop, {1})] = make_override(80);
  const auto r = apply_overrides(p, ov);
  REQUIRE(r.diagnostics.size() == 1);
  CHECK(r.diagnostics[0].kind == Kind::AmbiguousIdentity);
  CHECK(r.project.tracks[0].parts[0].notes[0].midi_note == 61);
  CHECK(r.project.tracks[0].parts[0].notes[1].midi_note == 61);
}

TEST_CASE("an override producing an invalid note is rejected", "[model]") {
  const auto p = project_with({loop_note(0)});
  const auto id = EventIdentity::from_source(kLoop, {0});
  {
    OverrideSet ov;
    ov[id] = make_override({}, {}, Ticks{0});
    const auto r = apply_overrides(p, ov);
    REQUIRE(r.diagnostics.size() == 1);
    CHECK(r.diagnostics[0].kind == Kind::InvalidOverride);
    CHECK(find(r.project, id).duration.value == 480);
  }
  {
    OverrideSet ov;
    ov[id] = make_override(128);
    CHECK(apply_overrides(p, ov).diagnostics.size() == 1);
  }
}

TEST_CASE("materialize bakes the override and detaches the event from its source", "[model]") {
  auto p = project_with({loop_note(0), loop_note(1)});
  const auto original = EventIdentity::from_source(kLoop, {1});
  OverrideSet ov;
  ov[original] = make_override(75, "baked");

  const auto fresh = materialize(p, ov, original);
  REQUIRE(fresh.has_value());
  CHECK(ov.empty());  // the override was folded into the note

  const auto n = find(p, *fresh);
  CHECK(n.midi_note == 75);
  CHECK(n.lyric == "baked");
  CHECK(n.provenance.origin == Origin::Materialized);
  CHECK(n.provenance.materialized_from == original);
  CHECK(n.provenance.location.file == "song.lvce");  // navigation info is retained
  CHECK(*n.identity.name == "~manual/1");

  // The loop regenerating its note no longer collides with, or overrides, the baked copy.
  p.tracks[0].parts[0].notes.push_back(loop_note(1));
  CHECK(validate(p).empty());
  OverrideSet again;
  again[original] = make_override(10);
  const auto r = apply_overrides(p, again);
  CHECK(r.diagnostics.empty());
  CHECK(find(r.project, *fresh).midi_note == 75);
  CHECK(find(r.project, original).midi_note == 10);
}

TEST_CASE("materialize without an override still detaches and allocates distinct identities", "[model]") {
  auto p = project_with({loop_note(0), loop_note(1)});
  OverrideSet ov;
  const auto a = materialize(p, ov, EventIdentity::from_source(kLoop, {0}));
  const auto b = materialize(p, ov, EventIdentity::from_source(kLoop, {1}));
  REQUIRE(a.has_value());
  REQUIRE(b.has_value());
  CHECK(*a != *b);
}

TEST_CASE("materialize refuses without changing anything", "[model]") {
  auto p = project_with({loop_note(0)});
  Note authored;
  authored.identity = *EventIdentity::named("intro");
  authored.provenance.origin = Origin::Authored;
  authored.duration = Ticks{480};
  p.tracks[0].parts[0].notes.push_back(authored);
  OverrideSet ov;

  CHECK_FALSE(materialize(p, ov, *EventIdentity::named("intro")).has_value());  // not generated
  CHECK_FALSE(materialize(p, ov, EventIdentity::from_source(kLoop, {7})).has_value());  // missing

  const auto id = EventIdentity::from_source(kLoop, {0});
  ov[id] = make_override({}, {}, Ticks{-5});
  const auto bad = materialize(p, ov, id);  // invalid baked result
  CHECK_FALSE(bad.has_value());
  CHECK(ov.size() == 1);
  CHECK(find(p, id).provenance.origin == Origin::Generated);
  CHECK(p.next_manual_serial == 1);  // no identity was consumed

  auto dup = project_with({loop_note(0), loop_note(0)});
  CHECK_FALSE(materialize(dup, ov, id).has_value());  // ambiguous
}

TEST_CASE("validate reports structural problems", "[model]") {
  Note bad_duration = loop_note(0);
  bad_duration.duration = Ticks{0};
  Note bad_pitch = loop_note(1);
  bad_pitch.midi_note = -1;
  const auto d = validate(project_with({bad_duration, bad_pitch, loop_note(2)}));
  REQUIRE(d.size() == 2);
  CHECK(d[0].kind == Kind::InvalidNote);
  CHECK(d[1].kind == Kind::InvalidNote);
  CHECK(validate(project_with({loop_note(0), loop_note(1)})).empty());
  CHECK(validate(project_with({loop_note(0), loop_note(0)})).size() == 1);
}

TEST_CASE("project timing maps are usable from the model", "[model]") {
  const auto p = project_with({loop_note(0)});
  const auto& part = p.tracks[0].parts[0];
  // Default 120 BPM: the part starts at tick 1920, i.e. 2 seconds in.
  CHECK(p.tempo.to_seconds(part.start).value == 2.0);
  CHECK(p.meter.to_bar_beat_tick(part.start) == BarBeatTick{1, 0, 0});
}
