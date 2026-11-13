#include <lvce/core/note_name.hpp>

#include <array>

namespace lvce::core {
namespace {

constexpr std::array<const char*, 12> kNames = {"C",  "C#", "D",  "D#", "E",  "F",
                                                "F#", "G",  "G#", "A",  "A#", "B"};

}  // namespace

std::string note_name(int midi_note) {
  const int octave = (midi_note >= 0 ? midi_note / 12 : -((11 - midi_note) / 12)) - 1;
  const int semitone = ((midi_note % 12) + 12) % 12;
  return std::string(kNames[static_cast<std::size_t>(semitone)]) + std::to_string(octave);
}

std::optional<int> parse_note_name(std::string_view name) {
  if (name.empty()) return std::nullopt;
  int semitone = 0;
  switch (name.front()) {
    case 'C': semitone = 0; break;
    case 'D': semitone = 2; break;
    case 'E': semitone = 4; break;
    case 'F': semitone = 5; break;
    case 'G': semitone = 7; break;
    case 'A': semitone = 9; break;
    case 'B': semitone = 11; break;
    default: return std::nullopt;
  }
  std::string_view rest = name.substr(1);
  if (!rest.empty() && rest.front() == '#') {
    ++semitone;
    rest.remove_prefix(1);
  }
  bool negative = false;
  if (!rest.empty() && rest.front() == '-') {
    negative = true;
    rest.remove_prefix(1);
  }
  if (rest.empty() || rest.size() > 2) return std::nullopt;
  int octave = 0;
  for (const char c : rest) {
    if (c < '0' || c > '9') return std::nullopt;
    octave = octave * 10 + (c - '0');
  }
  if (negative) octave = -octave;
  const int midi = (octave + 1) * 12 + semitone;
  if (midi < 0 || midi > 127) return std::nullopt;
  return midi;
}

}  // namespace lvce::core
