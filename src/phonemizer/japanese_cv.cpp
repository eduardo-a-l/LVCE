#include "japanese_cv.hpp"

#include <algorithm>
#include <numeric>

#include <lvce/phonemizer/kana.hpp>

namespace lvce::phonemizer {
namespace {

struct Resolved {
  std::string alias;
  voicebank::AliasRef entry;
  bool phrase_start = false;
  bool fell_back = false;
  std::vector<std::string> tried;
};

bool all_ascii_letters(std::string_view s) {
  if (s.empty()) return false;
  return std::all_of(s.begin(), s.end(), [](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); });
}

std::string trim(std::string_view s) {
  const auto is_ws = [](char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; };
  while (!s.empty() && is_ws(s.front())) s.remove_prefix(1);
  while (!s.empty() && is_ws(s.back())) s.remove_suffix(1);
  return std::string(s);
}

// "a か": a vowel (or n), a space, and what follows it.
bool is_vcv(std::string_view alias) {
  return alias.size() > 2 && alias[1] == ' ' && std::string_view("aiueon").find(alias[0]) != std::string_view::npos;
}

class Run {
 public:
  Run(const voicebank::Voicebank& bank, PhonemizeResult& out) : bank_(bank), out_(out) {}

  void note(const NoteInput& n) {
    const std::string lyric = trim(n.phonetic_hint ? *n.phonetic_hint : n.lyric);
    // Legato means the previous *sounding* note reaches this onset; a silent (empty-lyric) note in
    // between breaks the phrase.
    const bool legato = sounding_end_ && *sounding_end_ >= n.start.value;
    if (lyric.empty()) {
      diag(PhonemeDiagnostic::Severity::Note, "phonemizer.empty-lyric", "the note has no lyric, so it is silent", n);
      last_symbol_.reset();
      sounding_end_.reset();
      return;
    }
    if (lyric == "+") return continuation(n, legato);
    if (lyric == "ー") return long_vowel(n, legato);

    // 1. The lyric as one unit, exactly as written.
    if (auto r = resolve(lyric, n.midi_note, !legato)) {
      emit(n, 0, 1, lyric, *r);
      return;
    }
    // 2. Split into morae (romaji is converted to kana first).
    // A word of letters that is not romaji stays whole, so that it is reported as written.
    std::vector<std::string> morae;
    if (all_ascii_letters(lyric)) {
      const auto kana = kana::romaji_to_kana(lyric);
      morae = kana ? kana::split_morae(*kana) : std::vector<std::string>{lyric};
    } else {
      morae = kana::split_morae(lyric);
    }
    // A sokuon that opens the lyric takes its time from the previous note, so that the syllable
    // after it still starts on this note's beat. It stays a mora if the bank has a sample for it.
    bool closed = false;  // the next syllable follows a closure, i.e. silence
    std::size_t leading = 0;
    while (leading < morae.size() && kana::is_sokuon(morae[leading]) && !resolve(morae[leading], n.midi_note, false)) ++leading;
    if (leading > 0 && leading < morae.size()) {
      if (legato) close_previous(n.start.value);
      morae.erase(morae.begin(), morae.begin() + static_cast<std::ptrdiff_t>(leading));
      closed = true;
    }
    if (morae.empty()) return;
    const auto total = n.duration.value;
    if (static_cast<std::int64_t>(morae.size()) > total) {
      diag(PhonemeDiagnostic::Severity::Warning, "phonemizer.too-many-morae",
           "the note is too short for " + std::to_string(morae.size()) + " syllables; only the first " + std::to_string(total) + " are kept", n);
      morae.resize(static_cast<std::size_t>(std::max<std::int64_t>(total, 1)));
    }
    std::string previous_vowel;
    for (std::size_t i = 0; i < morae.size(); ++i) {
      std::string symbol = morae[i];
      if (kana::is_long_vowel_mark(symbol)) {
        const auto v = previous_vowel.empty() ? last_vowel() : std::optional<std::string>(previous_vowel);
        if (!v) {
          diag(PhonemeDiagnostic::Severity::Warning, "phonemizer.long-vowel-without-vowel",
               "'ー' has no vowel to repeat here", n);
          continue;
        }
        symbol = *v;
      }
      const bool joined = !closed && (legato || i > 0);
      closed = false;
      const auto r = resolve(symbol, n.midi_note, !joined);
      if (!r && kana::is_sokuon(symbol)) {  // silent for its share of the note
        last_symbol_.reset();
        sounding_end_.reset();
        closed = true;
        continue;
      }
      emit(n, static_cast<std::uint32_t>(i), morae.size(), symbol, r ? *r : unresolved(symbol, !joined));
      if (const auto v = kana::vowel_of(symbol)) previous_vowel = *v;
    }
  }

 private:
  const voicebank::Voicebank& bank_;
  PhonemizeResult& out_;
  std::optional<std::string> last_symbol_;  // symbol of the most recent phoneme, for ー and +
  std::optional<Resolved> last_resolved_;
  std::optional<std::int64_t> sounding_end_;  // end of the most recent note that produced phonemes

  void diag(PhonemeDiagnostic::Severity sev, std::string code, std::string message, const NoteInput& n) {
    out_.diagnostics.push_back(PhonemeDiagnostic{sev, std::move(code), std::move(message), n.identity});
  }

  // Ends the previous sound early (by a 16th note, at most half of it) to leave room for a closure.
  void close_previous(std::int64_t onset) {
    if (out_.events.empty()) return;
    PhonemeEvent& p = out_.events.back();
    const std::int64_t end = std::min(p.start.value + p.duration.value, onset);
    if (end <= p.start.value) return;  // overlapping notes: nothing that can be cut
    const std::int64_t cut = std::min(core::kTicksPerQuarter / 4, (end - p.start.value) / 2);
    p.duration = core::Ticks{end - cut - p.start.value};
  }

  std::optional<std::string> last_vowel() const { return last_symbol_ ? kana::vowel_of(*last_symbol_) : std::nullopt; }

  // The vowel (as VCV aliases spell it) that the previous sound ends on: a, i, u, e, o or n.
  std::optional<char> previous_sound() const {
    if (!last_symbol_) return std::nullopt;
    std::string symbol = *last_symbol_;
    if (all_ascii_letters(symbol)) {
      const auto kana = kana::romaji_to_kana(symbol);
      if (!kana) return std::nullopt;
      symbol = *kana;
    }
    if (symbol.ends_with("ん") || symbol.ends_with("ン")) return 'n';
    const auto v = kana::vowel_of(symbol);
    if (!v) return std::nullopt;
    if (*v == "あ") return 'a';
    if (*v == "い") return 'i';
    if (*v == "う") return 'u';
    if (*v == "え") return 'e';
    return 'o';
  }

  // Candidate aliases, best first. After silence: "- x", then "x". In legato: the VCV alias
  // "a x" (after whatever vowel came before), then "x", then "- x" rather than silence.
  std::vector<std::pair<std::string, bool>> candidates(const std::string& unit, bool after_silence) const {
    std::vector<std::string> spellings{unit};
    for (const auto& alt : {kana::to_hiragana(unit), kana::to_katakana(unit)}) {
      if (std::find(spellings.begin(), spellings.end(), alt) == spellings.end()) spellings.push_back(alt);
    }
    std::vector<std::pair<std::string, bool>> out;
    if (after_silence) {
      for (const auto& s : spellings) out.emplace_back("- " + s, true);
    } else if (const auto v = previous_sound()) {
      for (const auto& s : spellings) out.emplace_back(std::string(1, *v) + " " + s, false);
    }
    for (const auto& s : spellings) out.emplace_back(s, false);
    if (!after_silence) {
      for (const auto& s : spellings) out.emplace_back("- " + s, true);
    }
    return out;
  }

  std::optional<Resolved> resolve(const std::string& unit, int midi, bool after_silence) {
    Resolved r;
    for (const auto& [cand, is_phrase] : candidates(unit, after_silence)) {
      r.tried.push_back(cand);
      const auto res = bank_.resolve(midi, cand);
      if (res.refs && !res.refs->empty()) {
        r.alias = res.alias;
        r.entry = res.refs->front();
        r.phrase_start = is_phrase;
        r.fell_back = res.fell_back;
        return r;
      }
    }
    return std::nullopt;
  }

  Resolved unresolved(const std::string& unit, bool after_silence) const {
    Resolved r;
    for (const auto& [cand, p] : candidates(unit, after_silence)) {
      (void)p;
      r.tried.push_back(cand);
    }
    return r;
  }

  void emit(const NoteInput& n, std::uint32_t index, std::size_t count, const std::string& symbol, const Resolved& r) {
    const std::int64_t share = n.duration.value / static_cast<std::int64_t>(count);
    PhonemeEvent e;
    e.note = n.identity;
    e.index = index;
    e.symbol = symbol;
    e.alias = r.alias;
    e.midi_note = n.midi_note;
    e.vibrato = n.vibrato;
    e.expression = n.expression;
    if (!r.alias.empty()) e.entry = r.entry;
    e.start = core::Ticks{n.start.value + share * static_cast<std::int64_t>(index)};
    e.duration = index + 1 == count ? core::Ticks{n.start.value + n.duration.value - e.start.value} : core::Ticks{share};
    e.phrase_start = r.phrase_start;
    if (r.alias.empty()) {
      std::string tried;
      for (const auto& t : r.tried) tried += (tried.empty() ? "'" : ", '") + t + "'";
      diag(PhonemeDiagnostic::Severity::Warning, "phonemizer.alias-not-found",
           "the voicebank has no alias for '" + symbol + "' (tried " + tried + "); this note will be silent", n);
    } else if (r.fell_back) {
      diag(PhonemeDiagnostic::Severity::Note, "phonemizer.prefix-map-fallback",
           "the prefix.map alias for '" + symbol + "' does not exist; the plain alias '" + r.alias + "' was used", n);
    }
    last_symbol_ = symbol;
    last_resolved_ = r;
    sounding_end_ = n.start.value + n.duration.value;
    out_.events.push_back(std::move(e));
  }

  void continuation(const NoteInput& n, bool legato) {
    if (!last_symbol_ || !last_resolved_ || !legato) {
      diag(PhonemeDiagnostic::Severity::Warning, "phonemizer.continuation-without-previous",
           "'+' continues the previous note, but there is none directly before this one", n);
      return;
    }
    Resolved r = *last_resolved_;
    // In a VCV bank repeating the alias would sound its consonant again: sing on with "a あ".
    if (const auto v = last_vowel()) {
      const auto held = resolve(*v, n.midi_note, false);
      if (held && is_vcv(held->alias)) r = *held;
    }
    r.phrase_start = false;
    emit(n, 0, 1, *last_symbol_, r);
    out_.events.back().continuation = true;
  }

  void long_vowel(const NoteInput& n, bool legato) {
    const auto v = last_vowel();
    if (!v) {
      diag(PhonemeDiagnostic::Severity::Warning, "phonemizer.long-vowel-without-vowel", "'ー' has no vowel to repeat here", n);
      return;
    }
    const auto r = resolve(*v, n.midi_note, !legato);
    emit(n, 0, 1, *v, r ? *r : unresolved(*v, !legato));
  }
};

}  // namespace

PhonemizeResult JapaneseCvPhonemizer::phonemize(std::span<const NoteInput> notes, const voicebank::Voicebank& bank) const {
  PhonemizeResult out;
  std::vector<const NoteInput*> ordered;
  ordered.reserve(notes.size());
  for (const auto& n : notes) ordered.push_back(&n);
  std::stable_sort(ordered.begin(), ordered.end(), [](const NoteInput* a, const NoteInput* b) { return a->start < b->start; });
  Run run(bank, out);
  for (const NoteInput* n : ordered) run.note(*n);
  return out;
}

}  // namespace lvce::phonemizer
