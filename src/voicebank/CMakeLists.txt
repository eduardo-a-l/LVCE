add_library(lvce_voicebank voicebank.cpp text.cpp oto.cpp character.cpp loader.cpp library.cpp prefix_map.cpp inflate.cpp zip.cpp install.cpp)
add_library(lvce::voicebank ALIAS lvce_voicebank)
target_include_directories(lvce_voicebank PUBLIC ${PROJECT_SOURCE_DIR}/include)
target_link_libraries(lvce_voicebank PUBLIC lvce_core PRIVATE lvce_options)
target_compile_features(lvce_voicebank PUBLIC cxx_std_23)

# POSIX builds decode CP932 with iconv (on Windows the Win32 API is used instead).
if(NOT WIN32)
  find_package(Iconv REQUIRED)
  target_link_libraries(lvce_voicebank PRIVATE Iconv::Iconv)
endif()
