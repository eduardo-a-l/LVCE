#pragma once
// UTAU-style note names: sharps only ("C#4", never "Db4"), MIDI 60 = "C4", MIDI 0 = "C-1".
#include <optional>
#include <string>
#include <string_view>

namespace lvce::core {

[[nodiscard]] std::string note_name(int midi_note);
// Accepts exactly what note_name() produces; nullopt for anything else or outside MIDI 0..127.
[[nodiscard]] std::optional<int> parse_note_name(std::string_view name);

}  // namespace lvce::core
