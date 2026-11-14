add_executable(lvce_audio_probe audio_probe/main.cpp)
target_link_libraries(lvce_audio_probe PRIVATE lvce::audio lvce_options)

add_executable(lvce_render_probe render_probe/main.cpp)
target_link_libraries(lvce_render_probe PRIVATE lvce::render lvce::voicebank lvce::core lvce_options)
if(WIN32)
  target_link_libraries(lvce_render_probe PRIVATE shell32)
endif()

add_executable(lvce_install install/main.cpp)
target_link_libraries(lvce_install PRIVATE lvce::voicebank lvce_options)
if(WIN32)
  target_link_libraries(lvce_install PRIVATE shell32)
endif()
