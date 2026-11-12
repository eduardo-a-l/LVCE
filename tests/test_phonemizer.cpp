#include <catch2/catch_test_macros.hpp>
#include <lvce/phonemizer/phonemizer.hpp>

TEST_CASE("phonemizer module links", "[smoke]") {
  REQUIRE(lvce::phonemizer::module_name() == "phonemizer");
}
