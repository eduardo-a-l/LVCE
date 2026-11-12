#include <catch2/catch_test_macros.hpp>
#include <lvce/voicebank/voicebank.hpp>

TEST_CASE("voicebank module links", "[smoke]") {
  REQUIRE(lvce::voicebank::module_name() == "voicebank");
}
