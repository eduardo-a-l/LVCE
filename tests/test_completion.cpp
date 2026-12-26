#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include <lvce/app/completion.hpp>

using V = std::vector<std::string>;

namespace {
// The cursor is at the '|'.
lvce::app::Completion at(std::string s) {
  const auto cursor = s.find('|');
  s.erase(cursor, 1);
  return lvce::app::complete(s, cursor);
}
}  // namespace

TEST_CASE("completion: keywords and names in the source", "[app][completion]") {
  CHECK(at("tra|").words == V{"track"});
  CHECK(at("pattern hook() {} pattern horn() {} ho|").words == V{"hook", "horn"});
  CHECK(at("let melody = 1; me|").words == V{"melody", "meter"});
  CHECK(at("let メロ = 1; メ|").words == V{"メロ"});
  CHECK(at("no|").prefix == "no");
  CHECK(at("note|").words.empty());  // already whole
  CHECK(at("xyz|").words.empty());
  CHECK(at("note C4 1|").words.empty());
}

TEST_CASE("completion: annotations", "[app][completion]") {
  CHECK(at("@|").words == V{"flags", "id", "pan", "velocity", "vibrato", "volume"});
  CHECK(at("@v|").words == V{"velocity", "vibrato", "volume"});
  CHECK(at("@v|").annotation);
  CHECK(at("@volume(50) note C4 1/4; vo|").words == V{"voice"});  // not "volume", an annotation
}

TEST_CASE("completion: nothing in comments and strings", "[app][completion]") {
  CHECK(at("// tra|").words.empty());
  CHECK(at("/* tra| */").words.empty());
  CHECK(at("/* tra|").words.empty());
  CHECK(at("note C4 1/4 \"tra|\";").words.empty());
  CHECK(at("note C4 1/4 \"tra|").words.empty());
  CHECK(at("/* x */tra|").words == V{"track"});
  CHECK(at("// x\ntra|").words == V{"track"});
}
