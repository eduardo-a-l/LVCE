#include <catch2/catch_test_macros.hpp>
#include <lvce/audio/audio.hpp>

TEST_CASE("audio module links", "[smoke]") {
  REQUIRE(lvce::audio::module_name() == "audio");
}
