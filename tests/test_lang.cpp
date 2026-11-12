#include <catch2/catch_test_macros.hpp>
#include <lvce/lang/lang.hpp>

TEST_CASE("lang module links", "[smoke]") {
  REQUIRE(lvce::lang::module_name() == "lang");
}
