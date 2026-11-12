#include <catch2/catch_test_macros.hpp>
#include <lvce/render/render.hpp>

TEST_CASE("render module links", "[smoke]") {
  REQUIRE(lvce::render::module_name() == "render");
}
