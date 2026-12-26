#include <lvce/project/project_io.hpp>

#include <fstream>
#include <iterator>
#include <limits>

namespace lvce::project {
namespace {

using core::EventIdentity;
using core::Note;
using core::Provenance;
using core::Ticks;

// ======================= encoding =======================

Json::Object obj() { return {}; }
void put(Json::Object& o, std::string key, Json v) { o.emplace_back(std::move(key), std::move(v)); }

Json encode_u64(std::uint64_t v) { return Json(std::to_string(v)); }  // exact beyond 2^53

Json encode_identity(const EventIdentity& id) {
  auto o = obj();
  if (id.node.value != 0) put(o, "node", encode_u64(id.node.value));
  if (!id.path.empty()) {
    Json::Array a;
    for (const auto p : id.path) a.emplace_back(static_cast<std::int64_t>(p));
    put(o, "path", Json(std::move(a)));
  }
  if (id.name) put(o, "name", Json(*id.name));
  return Json(std::move(o));
}

const char* origin_name(Provenance::Origin o) {
  switch (o) {
    case Provenance::Origin::Authored: return "authored";
    case Provenance::Origin::Generated: return "generated";
    case Provenance::Origin::Materialized: return "materialized";
    case Provenance::Origin::Manual: return "manual";
  }
  return "authored";
}

Json encode_provenance(const Provenance& p) {
  auto o = obj();
  put(o, "origin", Json(origin_name(p.origin)));
  if (!p.location.file.empty() || p.location.line != 0 || p.location.column != 0) {
    auto l = obj();
    put(l, "file", Json(p.location.file));
    put(l, "line", Json(static_cast<std::int64_t>(p.location.line)));
    put(l, "column", Json(static_cast<std::int64_t>(p.location.column)));
    put(o, "location", Json(std::move(l)));
  }
  if (p.generator) put(o, "generator", Json(*p.generator));
  if (p.materialized_from) put(o, "materialized_from", encode_identity(*p.materialized_from));
  return Json(std::move(o));
}

Json encode_note(const Note& n) {
  auto o = obj();
  put(o, "identity", encode_identity(n.identity));
  put(o, "provenance", encode_provenance(n.provenance));
  put(o, "start", Json(n.start.value));
  put(o, "duration", Json(n.duration.value));
  put(o, "midi_note", Json(n.midi_note));
  put(o, "lyric", Json(n.lyric));
  if (n.phonetic_hint) put(o, "phonetic_hint", Json(*n.phonetic_hint));
  if (n.vibrato) {
    auto v = obj();
    put(v, "depth_cents", Json(n.vibrato->depth_cents));
    put(v, "rate_hz", Json(n.vibrato->rate_hz));
    put(v, "delay_s", Json(n.vibrato->delay_s));
    put(o, "vibrato", Json(std::move(v)));
  }
  if (n.expression.volume) put(o, "volume", Json(*n.expression.volume));
  if (n.expression.velocity) put(o, "velocity", Json(*n.expression.velocity));
  if (n.expression.flags) put(o, "flags", Json(*n.expression.flags));
  if (n.expression.pan) put(o, "pan", Json(*n.expression.pan));
  return Json(std::move(o));
}

// ======================= decoding =======================

using Result = std::expected<void, std::string>;
template <class T>
using Decoded = std::expected<T, std::string>;

std::string at(const std::string& path, std::string_view key) {
  return path.empty() ? std::string(key) : path + "." + std::string(key);
}
std::string at(const std::string& path, std::size_t index) { return path + "[" + std::to_string(index) + "]"; }

Decoded<const Json*> need(const Json& o, const std::string& path, std::string_view key) {
  if (!o.is_object()) return std::unexpected(path + ": expected an object");
  const Json* v = o.find(key);
  if (!v) return std::unexpected(at(path, key) + ": missing");
  return v;
}

Decoded<std::int64_t> as_int(const Json& v, const std::string& path) {
  if (!v.is_int()) return std::unexpected(path + ": expected an integer");
  return v.as_int();
}
Decoded<double> as_double(const Json& v, const std::string& path) {
  if (!v.is_number()) return std::unexpected(path + ": expected a number");
  return v.as_double();
}
Decoded<std::string> as_string(const Json& v, const std::string& path) {
  if (!v.is_string()) return std::unexpected(path + ": expected a string");
  return v.as_string();
}
Decoded<const Json::Array*> as_array(const Json& v, const std::string& path) {
  if (!v.is_array()) return std::unexpected(path + ": expected an array");
  return &v.as_array();
}
Decoded<std::uint64_t> as_u64(const Json& v, const std::string& path) {
  if (!v.is_string() || v.as_string().empty()) return std::unexpected(path + ": expected a decimal string");
  const std::string& s = v.as_string();
  std::uint64_t out = 0;
  for (const char c : s) {
    if (c < '0' || c > '9') return std::unexpected(path + ": expected a decimal string");
    const auto d = static_cast<std::uint64_t>(c - '0');
    if (out > (std::numeric_limits<std::uint64_t>::max() - d) / 10) return std::unexpected(path + ": number too large");
    out = out * 10 + d;
  }
  return out;
}
Decoded<std::uint32_t> as_u32(const Json& v, const std::string& path) {
  auto i = as_int(v, path);
  if (!i) return std::unexpected(i.error());
  if (*i < 0 || *i > static_cast<std::int64_t>(std::numeric_limits<std::uint32_t>::max())) {
    return std::unexpected(path + ": out of range");
  }
  return static_cast<std::uint32_t>(*i);
}
Decoded<int> as_small_int(const Json& v, const std::string& path) {
  auto i = as_int(v, path);
  if (!i) return std::unexpected(i.error());
  if (*i < std::numeric_limits<int>::min() || *i > std::numeric_limits<int>::max()) {
    return std::unexpected(path + ": out of range");
  }
  return static_cast<int>(*i);
}

void warn_unknown(const Json& o, const std::string& path, std::initializer_list<std::string_view> known,
                  std::vector<std::string>& warnings) {
  if (!o.is_object()) return;
  for (const auto& [k, v] : o.as_object()) {
    bool ok = false;
    for (const auto& name : known) ok = ok || name == k;
    if (!ok) warnings.push_back("ignored unknown field '" + at(path, k) + "'");
  }
}

// Evaluates `expr` (a Decoded<T>); on failure returns its error, otherwise binds `name`.
#define LVCE_TRY(name, expr)                         \
  auto name##_result = (expr);                       \
  if (!name##_result) return std::unexpected(name##_result.error()); \
  auto& name = *name##_result

Decoded<EventIdentity> decode_identity(const Json& j, const std::string& path, std::vector<std::string>& w) {
  if (!j.is_object()) return std::unexpected(path + ": expected an object");
  warn_unknown(j, path, {"node", "path", "name"}, w);
  EventIdentity id;
  if (const Json* n = j.find("node")) {
    LVCE_TRY(v, as_u64(*n, at(path, "node")));
    id.node.value = v;
  }
  if (const Json* p = j.find("path")) {
    LVCE_TRY(arr, as_array(*p, at(path, "path")));
    for (std::size_t i = 0; i < arr->size(); ++i) {
      LVCE_TRY(v, as_u32((*arr)[i], at(at(path, "path"), i)));
      id.path.push_back(v);
    }
  }
  if (const Json* nm = j.find("name")) {
    LVCE_TRY(v, as_string(*nm, at(path, "name")));
    id.name = std::move(v);
  }
  if (id.node.value == 0 && id.path.empty() && !id.name) return std::unexpected(path + ": identity is empty");
  return id;
}

Decoded<Provenance> decode_provenance(const Json& j, const std::string& path, std::vector<std::string>& w) {
  if (!j.is_object()) return std::unexpected(path + ": expected an object");
  warn_unknown(j, path, {"origin", "location", "generator", "materialized_from"}, w);
  Provenance p;
  LVCE_TRY(origin_j, need(j, path, "origin"));
  LVCE_TRY(origin, as_string(*origin_j, at(path, "origin")));
  if (origin == "authored") p.origin = Provenance::Origin::Authored;
  else if (origin == "generated") p.origin = Provenance::Origin::Generated;
  else if (origin == "materialized") p.origin = Provenance::Origin::Materialized;
  else if (origin == "manual") p.origin = Provenance::Origin::Manual;
  else return std::unexpected(at(path, "origin") + ": unknown origin '" + origin + "'");

  if (const Json* l = j.find("location")) {
    const std::string lp = at(path, "location");
    if (!l->is_object()) return std::unexpected(lp + ": expected an object");
    warn_unknown(*l, lp, {"file", "line", "column"}, w);
    if (const Json* f = l->find("file")) { LVCE_TRY(v, as_string(*f, at(lp, "file"))); p.location.file = std::move(v); }
    if (const Json* ln = l->find("line")) { LVCE_TRY(v, as_u32(*ln, at(lp, "line"))); p.location.line = v; }
    if (const Json* c = l->find("column")) { LVCE_TRY(v, as_u32(*c, at(lp, "column"))); p.location.column = v; }
  }
  if (const Json* g = j.find("generator")) { LVCE_TRY(v, as_string(*g, at(path, "generator"))); p.generator = std::move(v); }
  if (const Json* m = j.find("materialized_from")) {
    LVCE_TRY(v, decode_identity(*m, at(path, "materialized_from"), w));
    p.materialized_from = std::move(v);
  }
  return p;
}

Decoded<Note> decode_note(const Json& j, const std::string& path, std::vector<std::string>& w) {
  if (!j.is_object()) return std::unexpected(path + ": expected an object");
  warn_unknown(j, path, {"identity", "provenance", "start", "duration", "midi_note", "lyric", "phonetic_hint", "vibrato", "volume", "velocity", "flags", "pan"}, w);
  Note n;
  LVCE_TRY(id_j, need(j, path, "identity"));
  LVCE_TRY(id, decode_identity(*id_j, at(path, "identity"), w));
  n.identity = std::move(id);
  LVCE_TRY(pr_j, need(j, path, "provenance"));
  LVCE_TRY(pr, decode_provenance(*pr_j, at(path, "provenance"), w));
  n.provenance = std::move(pr);
  LVCE_TRY(st_j, need(j, path, "start"));
  LVCE_TRY(st, as_int(*st_j, at(path, "start")));
  n.start = Ticks{st};
  LVCE_TRY(du_j, need(j, path, "duration"));
  LVCE_TRY(du, as_int(*du_j, at(path, "duration")));
  n.duration = Ticks{du};
  LVCE_TRY(mi_j, need(j, path, "midi_note"));
  LVCE_TRY(mi, as_small_int(*mi_j, at(path, "midi_note")));
  n.midi_note = mi;
  LVCE_TRY(ly_j, need(j, path, "lyric"));
  LVCE_TRY(ly, as_string(*ly_j, at(path, "lyric")));
  n.lyric = std::move(ly);
  if (const Json* h = j.find("phonetic_hint")) { LVCE_TRY(v, as_string(*h, at(path, "phonetic_hint"))); n.phonetic_hint = std::move(v); }
  if (const Json* v = j.find("vibrato")) {
    const std::string p = at(path, "vibrato");
    if (!v->is_object()) return std::unexpected(p + ": expected an object");
    warn_unknown(*v, p, {"depth_cents", "rate_hz", "delay_s"}, w);
    core::Vibrato vib;
    LVCE_TRY(de_j, need(*v, p, "depth_cents"));
    LVCE_TRY(de, as_double(*de_j, at(p, "depth_cents")));
    LVCE_TRY(ra_j, need(*v, p, "rate_hz"));
    LVCE_TRY(ra, as_double(*ra_j, at(p, "rate_hz")));
    LVCE_TRY(dl_j, need(*v, p, "delay_s"));
    LVCE_TRY(dl, as_double(*dl_j, at(p, "delay_s")));
    vib.depth_cents = de;
    vib.rate_hz = ra;
    vib.delay_s = dl;
    n.vibrato = vib;
  }
  if (const Json* v = j.find("volume")) { LVCE_TRY(x, as_double(*v, at(path, "volume"))); n.expression.volume = x; }
  if (const Json* v = j.find("velocity")) { LVCE_TRY(x, as_double(*v, at(path, "velocity"))); n.expression.velocity = x; }
  if (const Json* v = j.find("flags")) { LVCE_TRY(x, as_string(*v, at(path, "flags"))); n.expression.flags = std::move(x); }
  if (const Json* v = j.find("pan")) { LVCE_TRY(x, as_double(*v, at(path, "pan"))); n.expression.pan = x; }
  return n;
}

Decoded<core::Part> decode_part(const Json& j, const std::string& path, std::vector<std::string>& w) {
  if (!j.is_object()) return std::unexpected(path + ": expected an object");
  warn_unknown(j, path, {"name", "start", "duration", "notes"}, w);
  core::Part part;
  LVCE_TRY(nm_j, need(j, path, "name"));
  LVCE_TRY(nm, as_string(*nm_j, at(path, "name")));
  part.name = std::move(nm);
  LVCE_TRY(st_j, need(j, path, "start"));
  LVCE_TRY(st, as_int(*st_j, at(path, "start")));
  part.start = Ticks{st};
  LVCE_TRY(du_j, need(j, path, "duration"));
  LVCE_TRY(du, as_int(*du_j, at(path, "duration")));
  part.duration = Ticks{du};
  LVCE_TRY(notes_j, need(j, path, "notes"));
  LVCE_TRY(notes, as_array(*notes_j, at(path, "notes")));
  for (std::size_t i = 0; i < notes->size(); ++i) {
    LVCE_TRY(n, decode_note((*notes)[i], at(at(path, "notes"), i), w));
    part.notes.push_back(std::move(n));
  }
  return part;
}

Decoded<core::Track> decode_track(const Json& j, const std::string& path, std::vector<std::string>& w) {
  if (!j.is_object()) return std::unexpected(path + ": expected an object");
  warn_unknown(j, path, {"name", "voicebank_id", "parts"}, w);
  core::Track t;
  LVCE_TRY(nm_j, need(j, path, "name"));
  LVCE_TRY(nm, as_string(*nm_j, at(path, "name")));
  t.name = std::move(nm);
  if (const Json* v = j.find("voicebank_id")) { LVCE_TRY(s, as_string(*v, at(path, "voicebank_id"))); t.voicebank_id = std::move(s); }
  LVCE_TRY(parts_j, need(j, path, "parts"));
  LVCE_TRY(parts, as_array(*parts_j, at(path, "parts")));
  for (std::size_t i = 0; i < parts->size(); ++i) {
    LVCE_TRY(p, decode_part((*parts)[i], at(at(path, "parts"), i), w));
    t.parts.push_back(std::move(p));
  }
  return t;
}

Decoded<std::pair<EventIdentity, core::NoteOverride>> decode_override(const Json& j, const std::string& path,
                                                                    std::vector<std::string>& w) {
  if (!j.is_object()) return std::unexpected(path + ": expected an object");
  warn_unknown(j, path, {"target", "start", "duration", "midi_note", "lyric"}, w);
  LVCE_TRY(t_j, need(j, path, "target"));
  LVCE_TRY(target, decode_identity(*t_j, at(path, "target"), w));
  core::NoteOverride o;
  if (const Json* v = j.find("start")) { LVCE_TRY(i, as_int(*v, at(path, "start"))); o.start = Ticks{i}; }
  if (const Json* v = j.find("duration")) { LVCE_TRY(i, as_int(*v, at(path, "duration"))); o.duration = Ticks{i}; }
  if (const Json* v = j.find("midi_note")) { LVCE_TRY(i, as_small_int(*v, at(path, "midi_note"))); o.midi_note = i; }
  if (const Json* v = j.find("lyric")) { LVCE_TRY(s, as_string(*v, at(path, "lyric"))); o.lyric = std::move(s); }
  return std::make_pair(std::move(target), std::move(o));
}

using Err = LoadError::Kind;
std::unexpected<LoadError> err(Err k, std::string m) { return std::unexpected(LoadError{k, std::move(m)}); }

}  // namespace

// ======================= public API =======================

std::expected<std::string, std::string> serialize(const ProjectDocument& doc) {
  const core::Project& p = doc.project;
  auto root = obj();
  put(root, "format", Json(std::string(kFormatName)));
  put(root, "version", Json(kFormatVersion));
  put(root, "name", Json(p.name));

  Json::Array tempo;
  for (const auto& c : p.tempo.changes()) {
    auto o = obj();
    put(o, "tick", Json(c.at.value));
    put(o, "bpm", Json(c.bpm));
    tempo.emplace_back(std::move(o));
  }
  put(root, "tempo", Json(std::move(tempo)));

  Json::Array meter;
  for (const auto& c : p.meter.changes()) {
    auto o = obj();
    put(o, "bar", Json(c.bar));
    put(o, "numerator", Json(static_cast<std::int64_t>(c.signature.numerator)));
    put(o, "denominator", Json(static_cast<std::int64_t>(c.signature.denominator)));
    meter.emplace_back(std::move(o));
  }
  put(root, "time_signatures", Json(std::move(meter)));
  put(root, "next_manual_serial", encode_u64(p.next_manual_serial));

  Json::Array tracks;
  for (const auto& t : p.tracks) {
    auto to = obj();
    put(to, "name", Json(t.name));
    if (t.voicebank_id) put(to, "voicebank_id", Json(*t.voicebank_id));
    Json::Array parts;
    for (const auto& part : t.parts) {
      auto po = obj();
      put(po, "name", Json(part.name));
      put(po, "start", Json(part.start.value));
      put(po, "duration", Json(part.duration.value));
      Json::Array notes;
      for (const auto& n : part.notes) notes.push_back(encode_note(n));
      put(po, "notes", Json(std::move(notes)));
      parts.emplace_back(std::move(po));
    }
    put(to, "parts", Json(std::move(parts)));
    tracks.emplace_back(std::move(to));
  }
  put(root, "tracks", Json(std::move(tracks)));

  Json::Array overrides;
  for (const auto& [target, ov] : doc.overrides) {
    auto o = obj();
    put(o, "target", encode_identity(target));
    if (ov.start) put(o, "start", Json(ov.start->value));
    if (ov.duration) put(o, "duration", Json(ov.duration->value));
    if (ov.midi_note) put(o, "midi_note", Json(*ov.midi_note));
    if (ov.lyric) put(o, "lyric", Json(*ov.lyric));
    overrides.emplace_back(std::move(o));
  }
  put(root, "overrides", Json(std::move(overrides)));
  return dump_json(Json(std::move(root)), true);
}

std::expected<void, std::string> run_migrations(Json& document, int from_version, int to_version,
                                                std::span<const Migration> table) {
  if (!document.is_object()) return std::unexpected("document is not an object");
  for (int v = from_version; v < to_version; ++v) {
    const auto index = static_cast<std::size_t>(v - 1);
    if (v < 1 || index >= table.size() || table[index] == nullptr) {
      return std::unexpected("no migration from version " + std::to_string(v));
    }
    if (auto r = table[index](document); !r) {
      return std::unexpected("migration from version " + std::to_string(v) + " failed: " + r.error());
    }
    for (auto& [key, value] : document.as_object()) {
      if (key == "version") value = Json(v + 1);
    }
  }
  return {};
}

std::expected<LoadedProject, LoadError> deserialize(std::string_view text) {
  auto parsed = parse_json(text);
  if (!parsed) {
    return err(Err::Syntax, "line " + std::to_string(parsed.error().line) + ", column " +
                                std::to_string(parsed.error().column) + ": " + parsed.error().message);
  }
  Json root = std::move(*parsed);

  const Json* format = root.find("format");
  if (!format || !format->is_string() || format->as_string() != kFormatName) {
    return err(Err::NotAProject, "this is not an LVCE project file");
  }
  const Json* version = root.find("version");
  if (!version || !version->is_int()) return err(Err::Invalid, "version: missing or not an integer");
  const std::int64_t file_version = version->as_int();
  if (file_version < 1) return err(Err::UnsupportedVersion, "invalid format version " + std::to_string(file_version));
  if (file_version > kFormatVersion) {
    return err(Err::UnsupportedVersion, "project format version " + std::to_string(file_version) +
                                            " is newer than this LVCE supports (" +
                                            std::to_string(kFormatVersion) + ")");
  }
  // No migrations exist yet: version 1 is the first format.
  if (auto m = run_migrations(root, static_cast<int>(file_version), kFormatVersion, {}); !m) {
    return err(Err::Invalid, m.error());
  }

  LoadedProject out;
  auto& w = out.warnings;
  warn_unknown(root, "", {"format", "version", "name", "tempo", "time_signatures", "next_manual_serial", "tracks", "overrides"}, w);

  const auto fail = [](const std::string& m) { return err(Err::Invalid, m); };
  const auto field = [&](std::string_view key) { return need(root, "", key); };

  auto name_j = field("name");
  if (!name_j) return fail(name_j.error());
  auto name = as_string(**name_j, "name");
  if (!name) return fail(name.error());
  out.document.project.name = std::move(*name);

  auto tempo_j = field("tempo");
  if (!tempo_j) return fail(tempo_j.error());
  auto tempo_a = as_array(**tempo_j, "tempo");
  if (!tempo_a) return fail(tempo_a.error());
  std::vector<core::TempoChange> tempo;
  for (std::size_t i = 0; i < (*tempo_a)->size(); ++i) {
    const Json& e = (**tempo_a)[i];
    const std::string p = at("tempo", i);
    warn_unknown(e, p, {"tick", "bpm"}, w);
    auto tj = need(e, p, "tick");
    if (!tj) return fail(tj.error());
    auto tick = as_int(**tj, at(p, "tick"));
    if (!tick) return fail(tick.error());
    auto bj = need(e, p, "bpm");
    if (!bj) return fail(bj.error());
    auto bpm = as_double(**bj, at(p, "bpm"));
    if (!bpm) return fail(bpm.error());
    tempo.push_back({Ticks{*tick}, *bpm});
  }
  auto tempo_map = core::TempoMap::create(std::move(tempo));
  if (!tempo_map) return fail("tempo: " + tempo_map.error());
  out.document.project.tempo = std::move(*tempo_map);

  auto meter_j = field("time_signatures");
  if (!meter_j) return fail(meter_j.error());
  auto meter_a = as_array(**meter_j, "time_signatures");
  if (!meter_a) return fail(meter_a.error());
  std::vector<core::TimeSignatureChange> meter;
  for (std::size_t i = 0; i < (*meter_a)->size(); ++i) {
    const Json& e = (**meter_a)[i];
    const std::string p = at("time_signatures", i);
    warn_unknown(e, p, {"bar", "numerator", "denominator"}, w);
    auto bj = need(e, p, "bar");
    if (!bj) return fail(bj.error());
    auto bar = as_int(**bj, at(p, "bar"));
    if (!bar) return fail(bar.error());
    auto nj = need(e, p, "numerator");
    if (!nj) return fail(nj.error());
    auto num = as_u32(**nj, at(p, "numerator"));
    if (!num) return fail(num.error());
    auto dj = need(e, p, "denominator");
    if (!dj) return fail(dj.error());
    auto den = as_u32(**dj, at(p, "denominator"));
    if (!den) return fail(den.error());
    meter.push_back({*bar, {*num, *den}});
  }
  auto meter_map = core::TimeSignatureMap::create(std::move(meter));
  if (!meter_map) return fail("time_signatures: " + meter_map.error());
  out.document.project.meter = std::move(*meter_map);

  auto serial_j = field("next_manual_serial");
  if (!serial_j) return fail(serial_j.error());
  auto serial = as_u64(**serial_j, "next_manual_serial");
  if (!serial) return fail(serial.error());
  out.document.project.next_manual_serial = *serial;

  auto tracks_j = field("tracks");
  if (!tracks_j) return fail(tracks_j.error());
  auto tracks_a = as_array(**tracks_j, "tracks");
  if (!tracks_a) return fail(tracks_a.error());
  for (std::size_t i = 0; i < (*tracks_a)->size(); ++i) {
    auto t = decode_track((**tracks_a)[i], at("tracks", i), w);
    if (!t) return fail(t.error());
    out.document.project.tracks.push_back(std::move(*t));
  }

  auto ov_j = field("overrides");
  if (!ov_j) return fail(ov_j.error());
  auto ov_a = as_array(**ov_j, "overrides");
  if (!ov_a) return fail(ov_a.error());
  for (std::size_t i = 0; i < (*ov_a)->size(); ++i) {
    auto o = decode_override((**ov_a)[i], at("overrides", i), w);
    if (!o) return fail(o.error());
    if (!out.document.overrides.emplace(std::move(o->first), std::move(o->second)).second) {
      return fail(at("overrides", i) + ": duplicate override target");
    }
  }

  out.diagnostics = core::validate(out.document.project);
  return out;
}

std::expected<void, std::string> save_project(const std::filesystem::path& path, const ProjectDocument& doc) {
  auto text = serialize(doc);
  if (!text) return std::unexpected("cannot serialize project: " + text.error());
  std::filesystem::path tmp = path;
  tmp += ".tmp";
  {
    std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
    if (!f) return std::unexpected("cannot create " + tmp.string());
    f.write(text->data(), static_cast<std::streamsize>(text->size()));
    f.flush();
    if (!f) {
      f.close();
      std::error_code ec;
      std::filesystem::remove(tmp, ec);
      return std::unexpected("failed writing " + tmp.string());
    }
  }
  std::error_code ec;
  std::filesystem::rename(tmp, path, ec);
  if (ec) {
    std::error_code ignore;
    std::filesystem::remove(tmp, ignore);
    return std::unexpected("cannot replace " + path.string() + ": " + ec.message());
  }
  return {};
}

std::expected<LoadedProject, LoadError> load_project(const std::filesystem::path& path) {
  std::ifstream f(path, std::ios::binary);
  if (!f) return err(Err::Io, "cannot open " + path.string());
  const std::string text((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
  if (f.bad()) return err(Err::Io, "error reading " + path.string());
  return deserialize(text);
}

}  // namespace lvce::project
