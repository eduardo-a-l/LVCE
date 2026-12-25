find_package(Qt6 QUIET COMPONENTS Widgets)
if(NOT Qt6_FOUND)
  message(STATUS "Qt 6 not found: the desktop application (lvce) is not built")
  return()
endif()
message(STATUS "Qt ${Qt6_VERSION} found: building the desktop application (lvce)")

add_executable(lvce_gui main.cpp highlighter.cpp editor.cpp theme.cpp piano_roll.cpp)
qt_add_resources(lvce_gui assets PREFIX "/" BASE assets FILES assets/logo.png)
if(WIN32)
  enable_language(RC)
  # The icon of the program file. The path is written out so that windres finds it from any folder.
  file(WRITE ${CMAKE_CURRENT_BINARY_DIR}/lvce.rc "IDI_ICON1 ICON \"${CMAKE_CURRENT_SOURCE_DIR}/assets/lvce.ico\"\n")
  target_sources(lvce_gui PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/lvce.rc)
endif()
set_target_properties(lvce_gui PROPERTIES OUTPUT_NAME lvce WIN32_EXECUTABLE ON)
target_link_libraries(lvce_gui PRIVATE Qt6::Widgets lvce::app lvce::audio lvce::lang lvce_options)

if(LVCE_BUILD_TESTS)
  # Runs the window without a display or sound card: load a song, render it, exit.
  enable_testing()
  add_test(NAME gui_smoke
           COMMAND lvce_gui --smoke ${CMAKE_CURRENT_SOURCE_DIR}/smoke)
  set_tests_properties(gui_smoke PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 60)
endif()
