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
