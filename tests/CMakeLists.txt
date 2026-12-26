include(FetchContent)
FetchContent_Declare(Catch2
  GIT_REPOSITORY https://github.com/catchorg/Catch2.git
  GIT_TAG v3.7.1)
FetchContent_MakeAvailable(Catch2)

add_executable(lvce_tests test_core.cpp test_lang.cpp test_voicebank.cpp test_phonemizer.cpp test_render.cpp test_audio.cpp test_project.cpp test_audio_device.cpp test_voicebank_parsing.cpp test_process.cpp test_utau_cli.cpp test_core_time.cpp test_core_model.cpp test_json.cpp test_project_io.cpp test_prefix_map.cpp test_inflate.cpp test_zip.cpp test_install.cpp test_resampler_probe.cpp test_install_tool.cpp test_sample_staging.cpp test_lexer.cpp test_parser.cpp test_sema.cpp test_eval.cpp test_render_plan.cpp test_audio_mix.cpp test_render_exec.cpp test_render_tool.cpp test_player.cpp test_session.cpp test_completion.cpp test_ustx.cpp test_edit.cpp)
target_link_libraries(lvce_tests PRIVATE lvce::app
  lvce::core lvce::lang lvce::voicebank lvce::phonemizer lvce::render lvce::audio lvce::project lvce::app
  Catch2::Catch2WithMain lvce_options)

# Helper executable driven by the process-runner tests.
add_executable(lvce_fake_tool helpers/fake_tool.cpp)
target_link_libraries(lvce_fake_tool PRIVATE lvce_options)
if(WIN32)
  target_link_libraries(lvce_fake_tool PRIVATE shell32)
endif()
foreach(t lvce_fake_resampler lvce_fake_wavtool)
  string(REPLACE "lvce_" "" base ${t})
  add_executable(${t} helpers/${base}.cpp)
  target_link_libraries(${t} PRIVATE lvce_options)
  add_dependencies(lvce_tests ${t})
endforeach()
add_dependencies(lvce_tests lvce_fake_tool)
target_compile_definitions(lvce_tests PRIVATE
  LVCE_FAKE_TOOL_PATH="$<TARGET_FILE:lvce_fake_tool>"
  LVCE_FAKE_RESAMPLER_PATH="$<TARGET_FILE:lvce_fake_resampler>"
  LVCE_FAKE_WAVTOOL_PATH="$<TARGET_FILE:lvce_fake_wavtool>")

if(LVCE_BUILD_TOOLS)
  add_dependencies(lvce_tests lvce_install lvce_render_cli)
  target_compile_definitions(lvce_tests PRIVATE
    LVCE_INSTALL_TOOL_PATH="$<TARGET_FILE:lvce_install>"
    LVCE_RENDER_TOOL_PATH="$<TARGET_FILE:lvce_render_cli>")
endif()

include(CTest)
include(${catch2_SOURCE_DIR}/extras/Catch.cmake)
catch_discover_tests(lvce_tests)
