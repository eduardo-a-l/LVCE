#include <string>

#include <catch2/catch_test_macros.hpp>

#include <lvce/app/edit.hpp>

namespace {
// Changes the note written at `line`, `column`; returns the new source, or "!" and the reason.
std::string edit(std::string source, std::uint32_t line, std::uint32_t column, int midi, std::int64_t ticks, int new_midi,
                 std::int64_t new_ticks) {
  const auto made = lvce::app::edit_note(source, {line, column, midi, ticks, new_midi, new_ticks});
  if (!made) return "!" + made.error();
  for (const auto& r : *made) source.replace(r.offset, r.length, r.text);
  return source;
}
std::string song(const std::string& body) { return "track t { part p {\n" + body + "\n} }"; }
}  // namespace

TEST_CASE("edit: a literal note's pitch and length", "[app][edit]") {
  CHECK(edit(song("note C4 1/4 \"a\";"), 2, 1, 60, 480, 62, 480) == song("note D4 1/4 \"a\";"));
  CHECK(edit(song("note C4 1/4 \"a\";"), 2, 1, 60, 480, 60, 720) == song("note C4 3/8 \"a\";"));
  CHECK(edit(song("note C4 1/4 \"あ\";"), 2, 1, 60, 480, 61, 1920) == song("note C#4 1/1 \"あ\";"));
  CHECK(edit(song("@volume(50) note C4 1/4;"), 2, 1, 60, 480, 59, 240) == song("@volume(50) note B3 1/8;"));
}

TEST_CASE("edit: what cannot be changed by dragging", "[app][edit]") {
  const auto refused = [](const std::string& s) { return s.starts_with("!"); };
  CHECK(refused(edit(song("for i in 0..2 { note C4 1/4; }"), 2, 17, 60, 480, 62, 480)));
  CHECK(refused(edit(song("note C4 + 2 1/4;"), 2, 1, 62, 480, 63, 480)));
  CHECK(refused(edit(song("let x = C4; note x 1/4;"), 2, 13, 60, 480, 62, 480)));
  CHECK(refused(edit(song("note C4 1/4 * 2;"), 2, 1, 60, 960, 60, 480)));
  CHECK(refused(edit(song("note C4 1/4;"), 2, 1, 65, 480, 62, 480)));  // the view is out of date
  CHECK(refused(edit("note", 1, 1, 60, 480, 62, 480)));
}

TEST_CASE("edit: lyric, split, rest and delete", "[app][edit]") {
  using A = lvce::app::NoteAction;
  const auto act = [](std::string source, A action, std::uint32_t column = 3, std::string_view lyric = {}) {
    const auto made = lvce::app::act_on_note(source, {2, column, 60, 480, 60, 480}, action, lyric);
    if (!made) return "!" + made.error();
    for (const auto& r : *made) source.replace(r.offset, r.length, r.text);
    return source;
  };
  const std::string one = song("  note C4 1/4 \"a\";");
  CHECK(act(one, A::Lyric, 3, "か") == song("  note C4 1/4 \"か\";"));
  CHECK(act(one, A::Lyric, 3, "a\"b") == song("  note C4 1/4 \"a\\\"b\";"));
  CHECK(act(song("  note C4 1/4;"), A::Lyric, 3, "ka") == song("  note C4 1/4 \"ka\";"));
  CHECK(act(one, A::Split) == song("  note C4 1/8 \"a\";\n  note C4 1/8 \"a\";"));
  CHECK(act(song("  @volume(50) note C4 1/4;"), A::Split) == song("  @volume(50) note C4 1/8;\n  @volume(50) note C4 1/8;"));
  CHECK(act(one, A::Rest) == song("  rest 1/4;"));
  CHECK(act(song("  @vibrato(20) note C4 1/4 \"a\";"), A::Rest) == song("  rest 1/4;"));
  CHECK(act(one, A::Remove) == "track t { part p {\n} }");
  CHECK(act("track t { part p {\n  note C4 1/4; note D4 1/4;\n} }", A::Remove) == "track t { part p {\n   note D4 1/4;\n} }");
  CHECK(act(song("  @id(\"x\") note C4 1/4;"), A::Split).starts_with("!"));
  CHECK(act(song("  note C4 1/4 \"a\" + \"b\";"), A::Lyric, 3, "c").starts_with("!"));
}

TEST_CASE("edit: adding a note", "[app][edit]") {
  const auto add = [](std::string source, std::int64_t gap, std::int64_t length = 480) {
    const auto made = lvce::app::add_note(source, {2, 1, 60, 480, 60, 480}, gap, length, 62, "a");
    if (!made) return "!" + made.error();
    for (const auto& r : *made) source.replace(r.offset, r.length, r.text);
    return source;
  };
  const std::string n = "note C4 1/4;";
  CHECK(add(song(n), 0) == song(n + "\nnote D4 1/4 \"a\";"));
  CHECK(add(song(n), 240) == song(n + "\nrest 1/8;\nnote D4 1/4 \"a\";"));
  // A rest is used up, so what follows stays where it was.
  CHECK(add(song(n + "\nrest 1/1;"), 480) == song(n + "\nrest 1/4;\nnote D4 1/4 \"a\";\nrest 1/2;"));
  CHECK(add(song(n + "\nrest 1/4;\nnote E4 1/4;"), 0) == song(n + "\nnote D4 1/4 \"a\";\nnote E4 1/4;"));
  CHECK(add(song(n + "\nrest 1/8;\nnote E4 1/4;"), 0) == song(n + "\nnote D4 1/8 \"a\";\nnote E4 1/4;"));  // shortened to fit
  CHECK(add(song(n + "\nnote E4 1/4;"), 240).starts_with("!"));
  CHECK(add(song(n + "\nrest 1/8;\nnote E4 1/4;"), 240).starts_with("!"));
}
