# Independent library targets. Qt/UI is intentionally absent from these layers.
foreach(m core lang voicebank phonemizer render audio project)
  add_subdirectory(${m})
endforeach()
