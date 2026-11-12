#include <catch2/catch_test_macros.hpp>
#include <lvce/core/core.hpp>

TEST_CASE("core module links", "[smoke]") {
  REQUIRE(lvce::core::module_name() == "core");
}
