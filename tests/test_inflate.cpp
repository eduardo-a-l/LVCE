#include <catch2/catch_test_macros.hpp>
#include <lvce/voicebank/inflate.hpp>

#include "helpers/deflate_fixtures.hpp"

using namespace lvce::voicebank;

TEST_CASE("crc32: known values", "[inflate]") {
  CHECK(crc32("") == 0u);
  CHECK(crc32("123456789") == 0xCBF43926u);  // the standard check value
  CHECK(crc32("hello") == 0x3610A686u);
  CHECK(crc32("456789", crc32("123")) == 0xCBF43926u);  // incremental
}

TEST_CASE("inflate: decodes every zlib-produced fixture", "[inflate]") {
  for (const auto& f : lvce::testing::deflate_fixtures()) {
    INFO(f.name);
    const auto r = inflate_raw(f.packed, 1 << 20);
    REQUIRE(r.has_value());
    CHECK(r->size() == f.size);
    CHECK(crc32(*r) == f.crc);
  }
}

TEST_CASE("inflate: exact content of the deterministic fixtures", "[inflate]") {
  for (const auto& f : lvce::testing::deflate_fixtures()) {
    const std::string name = f.name;
    const auto r = inflate_raw(f.packed, 1 << 20);
    REQUIRE(r.has_value());
    if (name == "hello") CHECK(*r == "hello");
    if (name == "stored") CHECK(*r == "stored block data 123");
    if (name == "fixed") CHECK(*r == std::string(40, 'a'));
    if (name == "repeat") {
      std::string expect;
      for (int i = 0; i < 100; ++i) expect += "abcabcabc";
      CHECK(*r == expect);  // overlapping back-references
    }
  }
}

TEST_CASE("inflate: the output limit is enforced", "[inflate]") {
  for (const auto& f : lvce::testing::deflate_fixtures()) {
    if (f.size == 0) continue;
    INFO(f.name);
    CHECK(inflate_raw(f.packed, f.size).has_value());           // exactly enough
    CHECK_FALSE(inflate_raw(f.packed, f.size - 1).has_value());  // one byte short
  }
  CHECK_FALSE(inflate_raw(lvce::testing::deflate_fixtures()[3].packed, 0).has_value());
}

TEST_CASE("inflate: truncated streams fail cleanly", "[inflate]") {
  for (const auto& f : lvce::testing::deflate_fixtures()) {
    if (f.packed.size() < 3) continue;
    INFO(f.name);
    const auto cut = f.packed.substr(0, f.packed.size() - 2);
    const auto r = inflate_raw(cut, 1 << 20);
    CHECK_FALSE(r.has_value());
  }
  CHECK_FALSE(inflate_raw("", 100).has_value());
}

TEST_CASE("inflate: malformed streams are rejected", "[inflate]") {
  CHECK_FALSE(inflate_raw(std::string("\x07", 1), 100).has_value());  // block type 3
  // Stored block whose NLEN is not the complement of LEN.
  CHECK_FALSE(inflate_raw(std::string("\x01\x05\x00\x00\x00hello", 10), 100).has_value());
  // Fixed-Huffman block whose first symbol is a distance reaching before the output start:
  // match (len 3, dist 1) with no prior output.
  CHECK_FALSE(inflate_raw(std::string("\x03\x02\x00", 3), 100).has_value());
}

TEST_CASE("inflate: corrupting any byte never crashes", "[inflate]") {
  // Not every corruption is detectable at this layer (the CRC catches the rest), but none may
  // crash, hang, or exceed the output limit.
  for (const auto& f : lvce::testing::deflate_fixtures()) {
    for (std::size_t i = 0; i < f.packed.size(); ++i) {
      for (const int flip : {0x01, 0x80, 0xFF}) {
        std::string bad = f.packed;
        bad[i] = static_cast<char>(static_cast<unsigned char>(bad[i]) ^ static_cast<unsigned>(flip));
        const auto r = inflate_raw(bad, 4096);
        if (r) REQUIRE(r->size() <= 4096);
      }
    }
  }
}
