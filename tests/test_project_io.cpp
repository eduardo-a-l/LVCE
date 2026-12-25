#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <limits>
#include <lvce/project/project_io.hpp>

using namespace lvce::core;
using namespace lvce::project;
namespace fs = std::filesystem;
using Origin = Provenance::Origin;
using Kind = LoadError::Kind;

namespace {

constexpr std::uint64_t kBigNode = std::numeric_limits<std::uint64_t>::max();

ProjectDocument sample() {
  ProjectDocument d;
  Project& p = d.project;
  p.name = "Demo \xEF\xBD\x98\xE3\x81\x8B \"quoted\"";
  p.tempo = *TempoMap::create({{Ticks{0}, 120.0}, {Ticks{1920}, 90.5}});
  p.meter = *TimeSignatureMap::create({{0, {4, 4}}, {2, {3, 4}}});

  Note generated;
  generated.identity = EventIdentity::from_source(SyntaxNodeId{kBigNode}, {0, 1});
  generated.provenance.origin = Origin::Generated;
  generated.provenance.location = {"songs/\xE6\x97\xA5\xE6\x9C\xAC.lvce", 3, 5};
  generated.provenance.generator = "for i in 0..4";
  generated.start = Ticks{0};
  generated.duration = Ticks{480};
  generated.midi_note = 60;
  generated.lyric = "\xEF\xBD\x98\xE3\x81\x8B";
  generated.phonetic_hint = "x ka";

  Note authored;
  authored.identity = *EventIdentity::named("intro");
  authored.provenance.origin = Origin::Authored;
  authored.start = Ticks{480};
  authored.duration = Ticks{240};
  authored.midi_note = 62;
  authored.lyric = "la";
  authored.vibrato = lvce::core::Vibrato{12.5, 6.0, 0.1};
  authored.expression = {90.0, 110.0, "g-2"};

  Note baked;
  baked.identity = EventIdentity::manual(1);
  baked.provenance.origin = Origin::Materialized;
  baked.provenance.materialized_from = generated.identity;
  baked.start = Ticks{720};
  baked.duration = Ticks{240};
  baked.midi_note = 64;
  baked.lyric = "baked";

  Part part;
  part.name = "verse";
  part.start = Ticks{1920};
  part.duration = Ticks{3840};
  part.notes = {generated, authored, baked};
  Track t;
  t.name = "lead";
  t.voicebank_id = "teto-standalone";
  t.parts.push_back(std::move(part));
  p.tracks.push_back(std::move(t));
  p.next_manual_serial = 2;

  NoteOverride o1;
  o1.start = Ticks{10};
  o1.midi_note = 70;
  o1.lyric = "hey";
  d.overrides[generated.identity] = o1;
  NoteOverride o2;
  o2.duration = Ticks{240};
  d.overrides[EventIdentity::from_source(SyntaxNodeId{5}, {})] = o2;
  return d;
}

std::string text_of(const ProjectDocument& d) {
  auto t = serialize(d);
  REQUIRE(t.has_value());
  return *t;
}

std::string replace_once(std::string text, const std::string& from, const std::string& to) {
  const auto pos = text.find(from);
  REQUIRE(pos != std::string::npos);
  text.replace(pos, from.size(), to);
  return text;
}

LoadError load_fails(const std::string& text) {
  auto r = deserialize(text);
  REQUIRE_FALSE(r.has_value());
  return r.error();
}

bool contains(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }

struct TempDir {
  fs::path path;
  TempDir() {
    static int counter = 0;
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    path = fs::temp_directory_path() / ("lvce_proj_" + std::to_string(stamp) + "_" + std::to_string(counter++));
    fs::create_directories(path);
  }
  ~TempDir() {
    std::error_code ec;
    fs::remove_all(path, ec);
  }
};

}  // namespace

TEST_CASE("project io: a full document round-trips exactly", "[projectio]") {
  const auto doc = sample();
  const auto text = text_of(doc);
  const auto loaded = deserialize(text);
  REQUIRE(loaded.has_value());
  CHECK(loaded->warnings.empty());
  CHECK(loaded->diagnostics.empty());
  CHECK(text_of(loaded->document) == text);  // byte-identical after a round trip

  const Project& p = loaded->document.project;
  CHECK(p.name == doc.project.name);
  CHECK(p.tempo.changes().size() == 2);
  CHECK(p.tempo.changes()[1].bpm == 90.5);
  CHECK(p.meter.signature_at_bar(2) == TimeSignature{3, 4});
  CHECK(p.next_manual_serial == 2);
  REQUIRE(p.tracks.size() == 1);
  CHECK(p.tracks[0].voicebank_id == "teto-standalone");
  const auto& notes = p.tracks[0].parts[0].notes;
  REQUIRE(notes.size() == 3);
  CHECK(notes[0].identity.node.value == kBigNode);  // exact beyond 2^53
  CHECK(notes[0].identity.path == std::vector<std::uint32_t>{0, 1});
  CHECK(notes[0].provenance.location.file == "songs/\xE6\x97\xA5\xE6\x9C\xAC.lvce");
  CHECK(notes[0].provenance.location.line == 3);
  CHECK(notes[0].provenance.generator == "for i in 0..4");
  CHECK(notes[0].lyric == "\xEF\xBD\x98\xE3\x81\x8B");
  CHECK(notes[0].phonetic_hint == "x ka");
  CHECK_FALSE(notes[0].vibrato);
  CHECK(notes[1].expression == lvce::core::Expression{90.0, 110.0, "g-2"});
  CHECK(notes[1].vibrato == lvce::core::Vibrato{12.5, 6.0, 0.1});
  CHECK(notes[1].identity == *EventIdentity::named("intro"));
  CHECK(notes[2].provenance.origin == Origin::Materialized);
  CHECK(notes[2].provenance.materialized_from == notes[0].identity);
  REQUIRE(loaded->document.overrides.size() == 2);
  const auto& o = loaded->document.overrides.at(notes[0].identity);
  CHECK(o.start == Ticks{10});
  CHECK(o.midi_note == 70);
  CHECK(o.lyric == "hey");
  CHECK_FALSE(o.duration.has_value());
}

TEST_CASE("project io: serialization is deterministic and pretty-printed UTF-8", "[projectio]") {
  const auto doc = sample();
  CHECK(text_of(doc) == text_of(doc));
  const auto text = text_of(doc);
  CHECK(contains(text, "\n  \"tracks\""));
  CHECK(contains(text, "\xEF\xBD\x98\xE3\x81\x98") == false);
  CHECK(contains(text, "\xEF\xBD\x98\xE3\x81\x8B"));  // written as raw UTF-8, not escaped
  CHECK(text.find('\r') == std::string::npos);
}

TEST_CASE("project io: a default project round-trips", "[projectio]") {
  ProjectDocument d;
  d.project.name = "empty";
  const auto loaded = deserialize(text_of(d));
  REQUIRE(loaded.has_value());
  CHECK(loaded->document.project.tracks.empty());
  CHECK(loaded->document.project.tempo.changes().size() == 1);
  CHECK(loaded->document.project.next_manual_serial == 1);
}

TEST_CASE("project io: syntax errors report a position", "[projectio]") {
  const auto e = load_fails("{\n  \"format\": \n");
  CHECK(e.kind == Kind::Syntax);
  CHECK(contains(e.message, "line"));
}

TEST_CASE("project io: other JSON is not a project", "[projectio]") {
  CHECK(load_fails("{}").kind == Kind::NotAProject);
  CHECK(load_fails("[]").kind == Kind::NotAProject);
  CHECK(load_fails("42").kind == Kind::NotAProject);
  CHECK(load_fails(R"({"format":"something-else","version":1})").kind == Kind::NotAProject);
}

TEST_CASE("project io: version handling", "[projectio]") {
  const auto text = text_of(sample());
  const auto newer = load_fails(replace_once(text, "\"version\": 1", "\"version\": 2"));
  CHECK(newer.kind == Kind::UnsupportedVersion);
  CHECK(contains(newer.message, "newer"));
  CHECK(load_fails(replace_once(text, "\"version\": 1", "\"version\": 0")).kind == Kind::UnsupportedVersion);
  CHECK(load_fails(replace_once(text, "\"version\": 1", "\"version\": \"1\"")).kind == Kind::Invalid);
  CHECK(load_fails(R"({"format":"lvce-project"})").kind == Kind::Invalid);
}

TEST_CASE("project io: errors name the offending field", "[projectio]") {
  const auto text = text_of(sample());
  auto e = load_fails(replace_once(text, "\"midi_note\": 60", "\"midi_note\": \"x\""));
  CHECK(e.kind == Kind::Invalid);
  CHECK(contains(e.message, "tracks[0].parts[0].notes[0].midi_note"));

  e = load_fails(replace_once(text, "\"origin\": \"generated\"", "\"origin\": \"mystery\""));
  CHECK(contains(e.message, "tracks[0].parts[0].notes[0].provenance.origin"));
  CHECK(contains(e.message, "mystery"));

  e = load_fails(replace_once(text, "\"lyric\": \"la\"", "\"lyrik\": \"la\""));
  CHECK(contains(e.message, "notes[1].lyric"));
  CHECK(contains(e.message, "missing"));

  e = load_fails(replace_once(text, "\"bpm\": 120.0", "\"bpm\": -5.0"));
  CHECK(contains(e.message, "tempo"));

  e = load_fails(replace_once(text, "\"denominator\": 4", "\"denominator\": 3"));
  CHECK(contains(e.message, "time_signatures"));

  e = load_fails(replace_once(text, "\"next_manual_serial\": \"2\"", "\"next_manual_serial\": \"-1\""));
  CHECK(contains(e.message, "next_manual_serial"));

  e = load_fails(replace_once(text, "\"next_manual_serial\": \"2\"", "\"next_manual_serial\": \"99999999999999999999\""));
  CHECK(contains(e.message, "too large"));

  e = load_fails(replace_once(text, "\"start\": 480", "\"start\": 4.5"));
  CHECK(contains(e.message, "expected an integer"));
}

TEST_CASE("project io: an empty identity is rejected", "[projectio]") {
  const auto text = text_of(sample());
  const auto e = load_fails(replace_once(text, "\"name\": \"intro\"", "\"junk\": 1"));
  CHECK(e.kind == Kind::Invalid);
  CHECK(contains(e.message, "identity is empty"));
}

TEST_CASE("project io: duplicate override targets are rejected", "[projectio]") {
  auto root = parse_json(text_of(sample()));
  REQUIRE(root.has_value());
  for (auto& [k, v] : root->as_object()) {
    if (k == "overrides") v.as_array().push_back(v.as_array()[0]);
  }
  const auto e = load_fails(*dump_json(*root));
  CHECK(contains(e.message, "duplicate override target"));
}

TEST_CASE("project io: unknown fields are reported, not silently dropped", "[projectio]") {
  auto root = parse_json(text_of(sample()));
  REQUIRE(root.has_value());
  root->as_object().emplace_back("future_feature", Json(1));
  for (auto& [k, v] : root->as_object()) {
    if (k == "tracks") v.as_array()[0].as_object().emplace_back("color", Json("red"));
  }
  const auto loaded = deserialize(*dump_json(*root));
  REQUIRE(loaded.has_value());
  REQUIRE(loaded->warnings.size() == 2);
  CHECK(contains(loaded->warnings[0], "future_feature"));
  CHECK(contains(loaded->warnings[1], "tracks[0].color"));
}

TEST_CASE("project io: model problems load as diagnostics", "[projectio]") {
  auto doc = sample();
  doc.project.tracks[0].parts[0].notes[1].identity = doc.project.tracks[0].parts[0].notes[0].identity;  // duplicate
  doc.project.tracks[0].parts[0].notes[2].duration = Ticks{0};                                          // invalid
  const auto loaded = deserialize(text_of(doc));
  REQUIRE(loaded.has_value());
  bool ambiguous = false, invalid = false;
  for (const auto& d : loaded->diagnostics) {
    ambiguous = ambiguous || d.kind == ModelDiagnostic::Kind::AmbiguousIdentity;
    invalid = invalid || d.kind == ModelDiagnostic::Kind::InvalidNote;
  }
  CHECK(ambiguous);
  CHECK(invalid);
}

TEST_CASE("project io: serializing unrepresentable text fails cleanly", "[projectio]") {
  auto doc = sample();
  doc.project.name = "bad \xFF bytes";
  CHECK_FALSE(serialize(doc).has_value());
}

TEST_CASE("project io: save and load through a file", "[projectio][file]") {
  TempDir d;
  const auto path = d.path / fs::path(u8"\u30D7\u30ED\u30B8\u30A7\u30AF\u30C8.lvce");
  const auto doc = sample();
  REQUIRE(save_project(path, doc).has_value());
  CHECK(fs::exists(path));
  CHECK_FALSE(fs::exists(fs::path(path).concat(".tmp")));  // no temporary left behind

  const auto loaded = load_project(path);
  REQUIRE(loaded.has_value());
  CHECK(text_of(loaded->document) == text_of(doc));

  auto changed = sample();
  changed.project.name = "second";
  REQUIRE(save_project(path, changed).has_value());  // overwrites
  CHECK(load_project(path)->document.project.name == "second");
}

TEST_CASE("project io: a failed save leaves the existing file intact", "[projectio][file]") {
  TempDir d;
  const auto path = d.path / "keep.lvce";
  REQUIRE(save_project(path, sample()).has_value());
  const auto before = text_of(load_project(path)->document);

  auto bad = sample();
  bad.project.name = "\xFF";
  CHECK_FALSE(save_project(path, bad).has_value());  // fails before touching the file
  CHECK(text_of(load_project(path)->document) == before);

  CHECK_FALSE(save_project(d.path / "no-such-dir" / "x.lvce", sample()).has_value());
}

TEST_CASE("project io: loading problems", "[projectio][file]") {
  TempDir d;
  const auto missing = load_project(d.path / "nope.lvce");
  REQUIRE_FALSE(missing.has_value());
  CHECK(missing.error().kind == Kind::Io);

  const auto bom = d.path / "bom.lvce";
  {
    std::ofstream f(bom, std::ios::binary);
    f << "\xEF\xBB\xBF" << text_of(sample());
  }
  CHECK(load_project(bom).has_value());  // BOM from a Windows editor is tolerated

  const auto crlf = d.path / "crlf.lvce";
  {
    std::string t = text_of(sample());
    std::string out;
    for (const char c : t) {
      if (c == '\n') out += '\r';
      out += c;
    }
    std::ofstream f(crlf, std::ios::binary);
    f << out;
  }
  CHECK(load_project(crlf).has_value());  // CRLF line endings are plain JSON whitespace
}

namespace {
std::expected<void, std::string> add_x(Json& d) {
  d.as_object().emplace_back("x", Json(1));
  return {};
}
std::expected<void, std::string> add_y(Json& d) {
  d.as_object().emplace_back("y", Json(2));
  return {};
}
std::expected<void, std::string> always_fail(Json&) { return std::unexpected("boom"); }
}  // namespace

TEST_CASE("project io: migrations run in order and advance the version", "[projectio][migrate]") {
  const Migration table[] = {add_x, add_y};  // v1->v2, v2->v3
  Json doc = *parse_json(R"({"format":"lvce-project","version":1})");
  REQUIRE(run_migrations(doc, 1, 3, table).has_value());
  CHECK(doc.find("version")->as_int() == 3);
  CHECK(doc.find("x") != nullptr);
  CHECK(doc.find("y") != nullptr);

  Json from2 = *parse_json(R"({"version":2})");
  REQUIRE(run_migrations(from2, 2, 3, table).has_value());
  CHECK(from2.find("x") == nullptr);  // only the needed step ran
  CHECK(from2.find("y") != nullptr);

  Json same = *parse_json(R"({"version":3})");
  CHECK(run_migrations(same, 3, 3, table).has_value());  // nothing to do
}

TEST_CASE("project io: migration failures are reported", "[projectio][migrate]") {
  const Migration table[] = {add_x};
  Json doc = *parse_json(R"({"version":1})");
  const auto missing = run_migrations(doc, 1, 3, table);  // no v2->v3
  REQUIRE_FALSE(missing.has_value());
  CHECK(contains(missing.error(), "version 2"));

  const Migration failing[] = {always_fail};
  Json doc2 = *parse_json(R"({"version":1})");
  const auto failed = run_migrations(doc2, 1, 2, failing);
  REQUIRE_FALSE(failed.has_value());
  CHECK(contains(failed.error(), "boom"));
  CHECK(doc2.find("version")->as_int() == 1);  // version not advanced on failure

  Json notobj = Json(Json::Array{});
  CHECK_FALSE(run_migrations(notobj, 1, 2, table).has_value());
}
