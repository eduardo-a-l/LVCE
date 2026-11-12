#include <catch2/catch_test_macros.hpp>
#include <lvce/project/project.hpp>

TEST_CASE("project module links", "[smoke]") {
  REQUIRE(lvce::project::module_name() == "project");
}
