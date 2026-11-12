include(FetchContent)
FetchContent_Declare(Catch2
  GIT_REPOSITORY https://github.com/catchorg/Catch2.git
  GIT_TAG v3.7.1)
FetchContent_MakeAvailable(Catch2)

add_executable(lvce_tests test_core.cpp test_lang.cpp test_voicebank.cpp test_phonemizer.cpp test_render.cpp test_audio.cpp test_project.cpp test_audio_device.cpp test_voicebank_parsing.cpp)
target_link_libraries(lvce_tests PRIVATE
  lvce::core lvce::lang lvce::voicebank lvce::phonemizer lvce::render lvce::audio lvce::project
  Catch2::Catch2WithMain lvce_options)

include(CTest)
include(${catch2_SOURCE_DIR}/extras/Catch.cmake)
catch_discover_tests(lvce_tests)
