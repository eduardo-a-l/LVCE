add_executable(lvce_audio_probe audio_probe/main.cpp)
target_link_libraries(lvce_audio_probe PRIVATE lvce::audio lvce_options)
