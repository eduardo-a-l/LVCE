#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <limits>
#include <lvce/project/json.hpp>

using namespace lvce::project;

namespace {
Json parse_ok(std::string_view s) {
  auto r = parse_json(s);
  REQUIRE(r.has_value());
  return *r;
}
}  // namespace

TEST_CASE("json: scalars", "[json]") {
  CHECK(parse_ok("null").is_null());
  CHECK(parse_ok("true").as_bool());
  CHECK_FALSE(parse_ok(" false ").as_bool());
  CHECK(parse_ok("0").as_int() == 0);
  CHECK(parse_ok("-17").as_int() == -17);
  CHECK(parse_ok("\"hi\"").as_string() == "hi");
}

TEST_CASE("json: integers stay exact at the int64 limits", "[json]") {
  const auto mx = parse_ok("9223372036854775807");
  const auto mn = parse_ok("-9223372036854775808");
  REQUIRE(mx.is_int());
  REQUIRE(mn.is_int());
  CHECK(mx.as_int() == std::numeric_limits<std::int64_t>::max());
  CHECK(mn.as_int() == std::numeric_limits<std::int64_t>::min());
  const auto big = parse_ok("9223372036854775808");  // out of range: becomes a double
  CHECK(big.is_double());
}

TEST_CASE("json: doubles", "[json]") {
  CHECK(parse_ok("1.5").as_double() == 1.5);
  CHECK(parse_ok("-2.5e3").as_double() == -2500.0);
  CHECK(parse_ok("1E2").is_double());
  CHECK(parse_ok("3").as_double() == 3.0);  // ints convert
  CHECK_FALSE(parse_json("1e999").has_value());
}

TEST_CASE("json: malformed numbers", "[json]") {
  for (const char* bad : {"01", "-", "1.", ".5", "1e", "+1", "--1", "0x10", "1.2.3", "NaN", "Infinity"}) {
    INFO(bad);
    CHECK_FALSE(parse_json(bad).has_value());
  }
}

TEST_CASE("json: string escapes and unicode", "[json]") {
  CHECK(parse_ok(R"("a\"b\\c\/d\b\f\n\r\t")").as_string() == "a\"b\\c/d\b\f\n\r\t");
  CHECK(parse_ok(R"("\u00e9")").as_string() == "\xC3\xA9");
  CHECK(parse_ok(R"("\ud83d\ude00")").as_string() == "\xF0\x9F\x98\x80");  // surrogate pair
  CHECK(parse_ok("\"\xEF\xBD\x98\xE3\x81\x8B\"").as_string() == "\xEF\xBD\x98\xE3\x81\x8B");  // raw UTF-8
}

TEST_CASE("json: bad strings are rejected", "[json]") {
  CHECK_FALSE(parse_json(R"("\ud83d")").has_value());          // lone high surrogate
  CHECK_FALSE(parse_json(R"("\ude00")").has_value());          // lone low surrogate
  CHECK_FALSE(parse_json(R"("\ud83d\u0041")").has_value());    // bad pair
  CHECK_FALSE(parse_json(R"("\x")").has_value());
  CHECK_FALSE(parse_json(R"("\u12")").has_value());
  CHECK_FALSE(parse_json("\"a\nb\"").has_value());             // raw control character
  CHECK_FALSE(parse_json("\"abc").has_value());
  CHECK_FALSE(parse_json("\"\xFF\"").has_value());             // invalid UTF-8
  CHECK_FALSE(parse_json("\"\xC0\x80\"").has_value());         // overlong encoding
  CHECK_FALSE(parse_json("\"\xED\xA0\x80\"").has_value());     // encoded surrogate
}

TEST_CASE("json: structures", "[json]") {
  const auto v = parse_ok(R"({"a": [1, 2, {"b": null}], "c": "x", "empty": {}, "none": []})");
  REQUIRE(v.is_object());
  CHECK(v.find("a")->as_array().size() == 3);
  CHECK(v.find("a")->as_array()[2].find("b")->is_null());
  CHECK(v.find("c")->as_string() == "x");
  CHECK(v.find("empty")->as_object().empty());
  CHECK(v.find("none")->as_array().empty());
  CHECK(v.find("missing") == nullptr);
  CHECK(v.as_object()[0].first == "a");  // member order preserved
}

TEST_CASE("json: structural errors", "[json]") {
  for (const char* bad : {"", "[", "{", "[1,]", "{\"a\":1,}", "{\"a\"}", "{a:1}", "[1 2]", "tru", "nul",
                          "[1] x", "{\"a\":1 \"b\":2}"}) {
    INFO(bad);
    CHECK_FALSE(parse_json(bad).has_value());
  }
}

TEST_CASE("json: duplicate keys are an error with a position", "[json]") {
  const auto r = parse_json("{\n  \"a\": 1,\n  \"a\": 2\n}");
  REQUIRE_FALSE(r.has_value());
  CHECK(r.error().line == 3);
  CHECK(r.error().column == 3);
  CHECK(r.error().message.find("duplicate") != std::string::npos);
}

TEST_CASE("json: error position", "[json]") {
  const auto r = parse_json("{\n  \"a\": x}");
  REQUIRE_FALSE(r.has_value());
  CHECK(r.error().line == 2);
  CHECK(r.error().column == 8);
}

TEST_CASE("json: nesting depth is bounded", "[json]") {
  CHECK(parse_json(std::string(100, '[') + std::string(100, ']')).has_value());
  CHECK_FALSE(parse_json(std::string(500, '[') + std::string(500, ']')).has_value());
}

TEST_CASE("json: a UTF-8 BOM is tolerated", "[json]") {
  CHECK(parse_ok("\xEF\xBB\xBF[1]").as_array().size() == 1);
}

TEST_CASE("json: write then read round-trips", "[json]") {
  Json::Object o;
  o.emplace_back("int", Json(std::int64_t{-42}));
  o.emplace_back("max", Json(std::numeric_limits<std::int64_t>::max()));
  o.emplace_back("dbl", Json(0.1));
  o.emplace_back("whole", Json(2.0));
  o.emplace_back("tiny", Json(1e-300));
  o.emplace_back("neg0", Json(-0.0));
  o.emplace_back("s", Json("q\"\\\n\t\x01 \xEF\xBD\x98"));
  o.emplace_back("arr", Json(Json::Array{Json(true), Json(), Json("x")}));
  o.emplace_back("empty", Json(Json::Array{}));
  const Json original{std::move(o)};
  for (const bool pretty : {true, false}) {
    const auto text = dump_json(original, pretty);
    REQUIRE(text.has_value());
    const auto back = parse_json(*text);
    REQUIRE(back.has_value());
    CHECK(*back == original);
    CHECK(back->find("whole")->is_double());  // 2.0 does not collapse to an integer
    CHECK(back->find("int")->is_int());
    CHECK(std::signbit(back->find("neg0")->as_double()));
  }
  CHECK(dump_json(Json(Json::Array{Json(1)}), false).value() == "[1]");
}

TEST_CASE("json: writer rejects what it cannot represent", "[json]") {
  CHECK_FALSE(dump_json(Json("\xFF")).has_value());
  CHECK_FALSE(dump_json(Json(std::nan(""))).has_value());
  CHECK_FALSE(dump_json(Json(std::numeric_limits<double>::infinity())).has_value());
  Json::Object o;
  o.emplace_back("\xFF", Json(1));
  CHECK_FALSE(dump_json(Json(std::move(o))).has_value());
}

TEST_CASE("json: utf8 validation", "[json]") {
  CHECK(is_valid_utf8(""));
  CHECK(is_valid_utf8("plain"));
  CHECK(is_valid_utf8("\xF0\x9F\x98\x80"));
  CHECK_FALSE(is_valid_utf8("\x80"));
  CHECK_FALSE(is_valid_utf8("\xE3\x81"));            // truncated
  CHECK_FALSE(is_valid_utf8("\xF4\x90\x80\x80"));    // above U+10FFFF
}
