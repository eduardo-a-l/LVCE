#include <lvce/app/ustx.hpp>

#include <algorithm>
#include <cmath>
#include <format>
#include <optional>
#include <set>

#include <lvce/phonemizer/kana.hpp>
#include <lvce/render/pitch.hpp>
#include <lvce/render/plan.hpp>

namespace lvce::app {
namespace {

namespace kana = phonemizer::kana;

std::string yaml_string(std::string_view s) {
  std::string out = "\"";
  for (const char c : s) {
    if (c == '"' || c == '\\') out += '\\';
    if (static_cast<unsigned char>(c) < 0x20) out += std::format("\\x{:02x}", static_cast<unsigned>(c));
    else out += c;
  }
  return out + "\"";
}

// What one lyric is sung as: kana morae, or the lyric itself if it is an alias or not Japanese.
std::vector<std::string> morae_of(const std::string& lyric) {
  if (lyric.find(' ') != std::string::npos || lyric == "+") return {lyric};
  const bool ascii = std::all_of(lyric.begin(), lyric.end(), [](char c) { return static_cast<unsigned char>(c) < 0x80; });
  if (!ascii) return kana::split_morae(lyric);
  if (const auto converted = kana::romaji_to_kana(lyric)) return kana::split_morae(*converted);
  return {lyric};
}

struct Out {
  std::int64_t start = 0, duration = 0;  // ticks from the start of the song
  std::size_t part = 0;
  std::string lyric;
  const core::Note* source = nullptr;
  std::optional<core::Vibrato> vibrato{};
};

// Resampler flags that OpenUtau has as expressions of their own.
std::vector<std::pair<std::string, int>> flag_expressions(const std::string& flags, bool& all) {
  std::vector<std::pair<std::string, int>> out;
  std::size_t i = 0;
  while (i < flags.size()) {
    const char letter = flags[i++];
    const std::size_t from = i;
    if (i < flags.size() && (flags[i] == '-' || flags[i] == '+')) ++i;
    int value = 0;
    bool digits = false;
    for (; i < flags.size() && flags[i] >= '0' && flags[i] <= '9'; ++i, digits = true) value = std::min(value * 10 + (flags[i] - '0'), 10000);
    if (digits && flags[from] == '-') value = -value;
    const char* name = letter == 'g' ? "gen" : letter == 'B' ? "bre" : letter == 'H' ? "lpf" : letter == 'P' ? "norm" : nullptr;
    if (name && digits) out.emplace_back(name, value);
    else all = false;
  }
  return out;
}

}  // namespace

Ustx to_ustx(const core::Project& project, const UstxOptions& options) {
  Ustx out;
  std::set<std::string> said;
  const auto warn = [&](std::string text) {
    if (said.insert(text).second) out.warnings.push_back(std::move(text));
  };
  const auto seconds = [&](std::int64_t t) { return project.tempo.to_seconds(core::Ticks{t}).value; };

  std::string& y = out.text;
  y = "name: " + yaml_string(options.name) + "\nustx_version: \"0.6\"\nresolution: 480\n";
  y += "time_signatures:\n";
  for (const auto& c : project.meter.changes()) {
    y += std::format("- bar_position: {}\n  beat_per_bar: {}\n  beat_unit: {}\n", c.bar, c.signature.numerator, c.signature.denominator);
  }
  y += "tempos:\n";
  for (const auto& c : project.tempo.changes()) y += std::format("- position: {}\n  bpm: {}\n", c.at.value, c.bpm);

  std::string tracks = "tracks:\n", parts = "voice_parts:\n";
  bool any_part = false;
  for (std::size_t t = 0; t < project.tracks.size(); ++t) {
    const auto& track = project.tracks[t];

    std::vector<std::pair<const core::Note*, std::pair<std::size_t, std::int64_t>>> notes;  // note, part, start
    for (std::size_t p = 0; p < track.parts.size(); ++p) {
      for (const auto& n : track.parts[p].notes) notes.push_back({&n, {p, track.parts[p].absolute_start(n).value}});
    }
    std::stable_sort(notes.begin(), notes.end(), [](const auto& a, const auto& b) { return a.second.second < b.second.second; });

    std::vector<Out> sung;
    std::string vowel;  // for the long vowel mark
    std::optional<double> pan;
    bool pan_varies = false;
    for (const auto& [n, place] : notes) {
      const double this_pan = n->expression.pan.value_or(0.0);
      pan_varies = pan_varies || (pan && *pan != this_pan);
      pan = this_pan;
      const std::string& lyric = n->phonetic_hint ? *n->phonetic_hint : n->lyric;
      if (lyric.empty()) continue;
      auto morae = morae_of(lyric);
      // An opening っ shortens the previous note, as in LVCE's own phonemizer.
      while (morae.size() > 1 && kana::is_sokuon(morae.front())) {
        if (!sung.empty()) {
          Out& before = sung.back();
          const std::int64_t end = std::min(before.start + before.duration, place.second);
          if (end > before.start) {
            before.duration = end - std::min(core::kTicksPerQuarter / 4, (end - before.start) / 2) - before.start;
          }
        }
        morae.erase(morae.begin());
      }
      const auto count = static_cast<std::int64_t>(morae.size());
      for (std::int64_t i = 0; i < count; ++i) {
        const std::int64_t from = n->duration.value * i / count, to = n->duration.value * (i + 1) / count;
        std::string m = morae[static_cast<std::size_t>(i)];
        if (kana::is_sokuon(m) || to <= from) continue;  // silence
        if (kana::is_long_vowel_mark(m) && !vowel.empty()) m = vowel;
        else if (const auto v = kana::vowel_of(m)) vowel = *v;
        Out o{place.second + from, to - from, place.first, std::move(m), n};
        if (i + 1 == count) o.vibrato = n->vibrato;
        sung.push_back(std::move(o));
      }
    }

    std::vector<render::PitchNote> line;
    for (const Out& o : sung) {
      line.push_back({core::Ticks{o.start}, core::Ticks{o.start + o.duration}, seconds(o.start), seconds(o.start + o.duration),
                      o.source->midi_note, false, 0.0, {}});
    }
    render::link_pitch_notes(line, render::PlanOptions{}.portamento_ms);

    if (pan_varies) warn("track '" + track.name + "' changes @pan between notes; OpenUtau pans whole tracks, so it is centred");
    const std::string singer = track.voicebank_id.value_or(options.singer);
    tracks += "- track_name: " + yaml_string(track.name) + "\n";
    if (!singer.empty()) tracks += "  singer: " + yaml_string(singer) + "\n";
    tracks += std::format("  volume: 0\n  pan: {}\n", pan_varies ? 0.0 : pan.value_or(0.0));

    for (std::size_t p = 0; p < track.parts.size(); ++p) {
      std::string body;
      const std::int64_t origin = track.parts[p].start.value;
      std::int64_t length = track.parts[p].duration.value;
      for (std::size_t i = 0; i < sung.size(); ++i) {
        const Out& o = sung[i];
        if (o.part != p) continue;
        length = std::max(length, o.start + o.duration - origin);
        body += std::format("  - position: {}\n    duration: {}\n    tone: {}\n    lyric: {}\n", o.start - origin, o.duration,
                            o.source->midi_note, yaml_string(o.lyric));
        // Pitch points: x in ms from the note's start, y in tenths of a semitone from its tone.
        const bool linked = line[i].linked && line[i].glide_s > 0.0;
        const double half_ms = linked ? line[i].glide_s * 1000.0 : 40.0;
        const int from = linked ? (line[i - 1].midi - line[i].midi) * 10 : 0;
        body += std::format("    pitch:\n      data:\n      - {{x: {:.1f}, y: {}, shape: io}}\n      - {{x: {:.1f}, y: 0, shape: io}}\n      snap_first: {}\n",
                            -half_ms, from, half_ms, linked);
        const double ms = (line[i].end_s - line[i].onset_s) * 1000.0;
        double length_pc = 0, period = 175, depth = 25, fade_in = 10, fade_out = 10;
        if (o.vibrato && o.vibrato->depth_cents > 0 && o.vibrato->rate_hz > 0 && ms > 0) {
          const double held = std::min(o.vibrato->delay_s * 1000.0, ms / 2.0);
          length_pc = 100.0 * (ms - held) / ms;
          period = std::clamp(1000.0 / o.vibrato->rate_hz, 5.0, 500.0);
          depth = std::clamp(o.vibrato->depth_cents, 5.0, 200.0);
          fade_in = std::min(100.0 * 150.0 / (ms - held), 50.0);  // LVCE fades in over 150 ms, out over 100 ms
          fade_out = std::min(100.0 * 100.0 / (ms - held), 50.0);
          if (period != 1000.0 / o.vibrato->rate_hz || depth != o.vibrato->depth_cents) {
            warn("some vibrato is outside OpenUtau's limits (depth 5-200 cents, 2-200 Hz) and was limited");
          }
        }
        body += std::format("    vibrato: {{length: {:.1f}, period: {:.1f}, depth: {:.1f}, in: {:.1f}, out: {:.1f}, shift: 0, drift: 0, vol_link: 0}}\n",
                            length_pc, period, depth, fade_in, fade_out);
        std::vector<std::pair<std::string, long>> expressions;
        const auto& e = o.source->expression;
        if (e.velocity) expressions.emplace_back("vel", std::lround(*e.velocity));
        if (e.volume) expressions.emplace_back("vol", std::lround(*e.volume));
        if (e.flags) {
          bool all = true;
          for (const auto& [name, value] : flag_expressions(*e.flags, all)) expressions.emplace_back(name, value);
          if (!all) warn("the flags \"" + *e.flags + "\" were only partly carried over (g, B, H and P are)");
        }
        body += expressions.empty() ? "    phoneme_expressions: []\n" : "    phoneme_expressions:\n";
        for (const auto& [name, value] : expressions) body += std::format("    - {{index: 0, abbr: {}, value: {}}}\n", name, value);
        body += "    phoneme_overrides: []\n";
      }
      if (body.empty()) continue;
      any_part = true;
      parts += "- name: " + yaml_string(track.parts[p].name) + std::format("\n  track_no: {}\n  position: {}\n  duration: {}\n  notes:\n", t, origin, length) + body;
    }
  }
  y += project.tracks.empty() ? std::string("tracks: []\n") : tracks;
  y += any_part ? parts : std::string("voice_parts: []\n");
  return out;
}

}  // namespace lvce::app
