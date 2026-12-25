#include <lvce/render/plan.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <system_error>

namespace lvce::render {
namespace {

std::string utf8(const std::filesystem::path& p) {
  const auto u = p.u8string();
  return std::string(u.begin(), u.end());
}

std::string num(double v) {
  char buf[40];
  std::snprintf(buf, sizeof buf, "%.9g", v);
  return buf;
}

std::uint64_t fnv1a(const std::string& s) {
  std::uint64_t h = 1469598103934665603ULL;
  for (const char c : s) {
    h ^= static_cast<unsigned char>(c);
    h *= 1099511628211ULL;
  }
  return h;
}

std::string file_stamp(const std::filesystem::path& p) {
  std::error_code ec;
  const auto size = std::filesystem::file_size(p, ec);
  if (ec) return "absent";
  const auto mtime = std::filesystem::last_write_time(p, ec);
  const auto ticks = ec ? 0 : static_cast<long long>(mtime.time_since_epoch().count());
  return std::to_string(size) + ":" + std::to_string(ticks);
}

constexpr std::size_t kMaxPitchPoints = 8000;  // keeps the command line far below the 32 KB process limit

// One note of the pitch line. `glide_s` is half the length of the glide INTO this note from the
// previous one; `linked` says there is a previous note that touches it.
struct PitchNote {
  core::Ticks start, end;
  double onset_s = 0, end_s = 0;
  int midi = 60;
  bool linked = false;
  double glide_s = 0;
  std::optional<core::Vibrato> vibrato{};
};

// Vibrato of one note at time t: starts after its delay, fades in and out, and is over before the
// glide into the next note begins (at `until`).
double vibrato_at(const PitchNote& n, double until, double t) {
  if (!n.vibrato) return 0.0;
  const double start = n.onset_s + std::min(n.vibrato->delay_s, (n.end_s - n.onset_s) / 2.0);
  if (t <= start || t >= until) return 0.0;
  const double envelope = std::min({1.0, (t - start) / 0.15, (until - t) / 0.1});
  return n.vibrato->depth_cents * envelope * std::sin(2.0 * 3.14159265358979323846 * n.vibrato->rate_hz * (t - start));
}

// Pitch in cents at time t, within the phrase that contains line[at].
double pitch_at(const std::vector<PitchNote>& line, std::size_t at, double t) {
  // Find the note of the phrase that owns t; a glide window belongs to the later note.
  std::size_t i = at;
  while (line[i].linked && t < line[i].onset_s - line[i].glide_s) --i;
  while (i + 1 < line.size() && line[i + 1].linked && t >= line[i + 1].onset_s - line[i + 1].glide_s) ++i;
  const PitchNote& n = line[i];
  const bool glides_on = i + 1 < line.size() && line[i + 1].linked;
  const double until = glides_on ? line[i + 1].onset_s - line[i + 1].glide_s : n.end_s;
  const double cents = n.midi * 100.0;
  if (!n.linked || n.glide_s <= 0.0 || t >= n.onset_s + n.glide_s) return cents + vibrato_at(n, until, t);
  const double x = std::clamp((t - (n.onset_s - n.glide_s)) / (2.0 * n.glide_s), 0.0, 1.0);
  const double from = line[i - 1].midi * 100.0;
  return from + (cents - from) * (0.5 - 0.5 * std::cos(3.14159265358979323846 * x));
}

struct Candidate {
  const phonemizer::PhonemeEvent* event = nullptr;
  const voicebank::ResolvedEntry* entry = nullptr;
  double pre_ms = 0;
  double overlap_ms = 0;
};

}  // namespace

std::string RenderKey::filename_stem() const {
  char buf[20];
  std::snprintf(buf, sizeof buf, "%016llx", static_cast<unsigned long long>(hash));
  return buf;
}

std::string default_sample_fingerprint(const std::filesystem::path& sample) {
  std::filesystem::path frq = sample;
  frq.replace_extension();
  frq += "_wav.frq";  // the f0 analysis many resamplers read; it changes the rendered pitch contour
  return file_stamp(sample) + "|" + file_stamp(frq);
}

RenderPlan plan_render(const core::TempoMap& tempo, std::span<const phonemizer::PhonemeEvent> events,
                       const voicebank::Voicebank& bank, const PlanOptions& options) {
  RenderPlan plan;
  const auto fingerprint = options.sample_fingerprint ? options.sample_fingerprint : default_sample_fingerprint;
  auto diag = [&](PlanDiagnostic::Severity sev, std::string code, std::string message, const phonemizer::PhonemeEvent& e) {
    plan.diagnostics.push_back(PlanDiagnostic{sev, std::move(code), std::move(message), e.note});
  };

  std::vector<const phonemizer::PhonemeEvent*> ordered;
  ordered.reserve(events.size());
  for (const auto& e : events) ordered.push_back(&e);
  std::stable_sort(ordered.begin(), ordered.end(), [](const auto* a, const auto* b) {
    return a->start != b->start ? a->start < b->start : a->index < b->index;
  });

  // Which events can actually be rendered; the others are silence (and break adjacency).
  std::vector<std::optional<Candidate>> cands(ordered.size());
  for (std::size_t i = 0; i < ordered.size(); ++i) {
    const auto& e = *ordered[i];
    if (!e.resolved() || !e.entry || e.duration.value <= 0) continue;  // already reported by the phonemizer
    const auto& entry = bank.at(*e.entry);
    if (!entry.sample_exists) {
      diag(PlanDiagnostic::Severity::Warning, "render.sample-missing",
           "the sample file for alias '" + e.alias + "' does not exist: " + utf8(entry.sample_path) + "; this phoneme will be silent", e);
      continue;
    }
    Candidate c;
    c.event = &e;
    c.entry = &entry;
    if (entry.oto.preutterance < 0) {
      diag(PlanDiagnostic::Severity::Note, "render.negative-preutterance",
           "alias '" + e.alias + "' has a negative preutterance; it was treated as 0", e);
    }
    c.pre_ms = std::max(0.0, entry.oto.preutterance);
    // A NEGATIVE overlap is normal (50 of the 319 entries of the Kasane Teto bank have -10) and is
    // kept: it means "do not crossfade, leave a gap of that size before this phoneme", and the
    // audible-length formula below then ends the previous phoneme that much before this one starts.
    c.overlap_ms = entry.oto.overlap;
    // UTAU consonant velocity: the resampler stretches the consonant by 2^((100 - v) / 100), so the
    // points measured inside it move by the same factor.
    const double stretch = std::exp2((100.0 - e.expression.velocity.value_or(100.0)) / 100.0);
    c.pre_ms *= stretch;
    c.overlap_ms *= stretch;
    cands[i] = c;
  }

  auto end_ticks = [](const phonemizer::PhonemeEvent& e) { return e.start.value + e.duration.value; };

  // The pitch line: one entry per note that renders something, in time order.
  std::vector<PitchNote> line;
  std::vector<std::size_t> line_of(ordered.size(), 0);
  for (std::size_t i = 0; i < ordered.size(); ++i) {
    if (!cands[i]) continue;
    const auto& e = *ordered[i];
    const core::Ticks end{e.start.value + e.duration.value};
    // Phonemes of one note follow each other; they extend that note's entry.
    if (!line.empty() && i > 0 && cands[i - 1] && ordered[i - 1]->note == e.note) {
      line.back().end = std::max(line.back().end, end);
      line.back().end_s = tempo.to_seconds(line.back().end).value;
    } else {
      line.push_back({e.start, end, tempo.to_seconds(e.start).value, tempo.to_seconds(end).value, e.midi_note, false, 0.0, e.vibrato});
    }
    line_of[i] = line.size() - 1;
  }
  for (std::size_t i = 1; i < line.size(); ++i) {
    PitchNote& n = line[i];
    const PitchNote& before = line[i - 1];
    n.linked = options.portamento_ms > 0.0 && before.end.value == n.start.value;
    if (n.linked) {
      n.glide_s = std::min({options.portamento_ms / 2000.0, (before.end_s - before.onset_s) / 2.0, (n.end_s - n.onset_s) / 2.0});
    }
  }

  double min_start = 0;
  for (std::size_t i = 0; i < ordered.size(); ++i) {
    if (!cands[i]) continue;
    const Candidate& c = *cands[i];
    const auto& e = *c.event;
    // Adjacent means the neighbour starts no later than this phoneme ends (legato or overlapping).
    const Candidate* prev = (i > 0 && cands[i - 1] && end_ticks(*cands[i - 1]->event) >= e.start.value) ? &*cands[i - 1] : nullptr;
    const Candidate* next = (i + 1 < ordered.size() && cands[i + 1] && cands[i + 1]->event->start.value <= end_ticks(e)) ? &*cands[i + 1] : nullptr;

    const double onset_s = tempo.to_seconds(e.start).value;
    const double end_s = tempo.to_seconds(core::Ticks{end_ticks(e)}).value;
    const double length_ms = (end_s - onset_s) * 1000.0;
    const double tail_ms = next ? next->overlap_ms - next->pre_ms : 0.0;
    double after_onset_ms = length_ms + tail_ms;
    if (after_onset_ms < options.min_audible_ms) {
      diag(PlanDiagnostic::Severity::Warning, "render.masked-by-next",
           "the next phoneme's preutterance covers almost all of '" + e.alias + "'; it is kept for " + num(options.min_audible_ms) + " ms", e);
      after_onset_ms = options.min_audible_ms;
    }
    const double audible_ms = c.pre_ms + after_onset_ms;
    const double granularity = std::max(1.0, options.request_granularity_ms);
    const double request_ms = std::ceil(audible_ms / granularity) * granularity;

    RenderSegment seg;
    seg.note = e.note;
    seg.index = e.index;
    seg.alias = e.alias;
    seg.onset_s = onset_s;
    seg.start_s = onset_s - c.pre_ms / 1000.0;
    seg.audible_s = audible_ms / 1000.0;
    seg.follows_previous = prev != nullptr;
    seg.precedes_next = next != nullptr;
    // A crossfade needs a positive overlap; otherwise (rest, or a negative overlap) use the short default.
    const double fade_in_ms = prev && c.overlap_ms > 0 ? c.overlap_ms : options.default_fade_in_ms;
    const double fade_out_ms = next && next->overlap_ms > 0 ? next->overlap_ms : options.default_fade_out_ms;
    seg.fade_in_s = std::min(fade_in_ms, audible_ms) / 1000.0;
    seg.fade_out_s = std::min(fade_out_ms, audible_ms) / 1000.0;

    ResamplerRequest& r = seg.request;
    r.input_wav = c.entry->sample_path;
    r.midi_note = e.midi_note;
    r.velocity = e.expression.velocity.value_or(100.0);
    r.flags = e.expression.flags.value_or(options.flags);
    r.offset_ms = c.entry->oto.offset;
    r.length_ms = request_ms;
    r.consonant_ms = c.entry->oto.consonant;
    r.cutoff_ms = c.entry->oto.cutoff;
    // The note's volume is applied by the mixer, not the resampler: straycat-rs normalizes every
    // render to the same peak by default, which cancels its volume argument (measured). This also
    // means a volume change needs no re-render.
    r.volume = 100.0;
    seg.gain = e.expression.volume.value_or(100.0) / 100.0;
    r.modulation = 0.0;
    r.tempo_bpm = tempo.bpm_at(e.start);
    // The pitch curve, in cents relative to this note, spanning the requested length. Resamplers need one: straycat-rs builds an
    // interpolator from it and PANICS on an empty curve (verified on a real run), so an empty pitch
    // string is not "no bend". UTAU samples the curve 96 times per quarter note, i.e.
    // tempo * 96 / 60 points per second; two extra points keep the end covered.
    {
      const double seconds = request_ms / 1000.0;
      const double wanted = std::ceil(seconds * r.tempo_bpm * 96.0 / 60.0) + 2.0;
      const std::size_t points = static_cast<std::size_t>(std::min(wanted, static_cast<double>(kMaxPitchPoints)));
      if (wanted > static_cast<double>(kMaxPitchPoints)) {
        diag(PlanDiagnostic::Severity::Note, "render.pitch-curve-capped",
             "'" + e.alias + "' is so long that its pitch curve was capped at " + std::to_string(kMaxPitchPoints) + " points", e);
      }
      r.pitch_bend_cents.assign(points, 0);
      const double per_second = r.tempo_bpm * 96.0 / 60.0;
      bool clamped = false;
      for (std::size_t p = 0; p < points; ++p) {
        const double t = seg.start_s + static_cast<double>(p) / per_second;
        const double bend = pitch_at(line, line_of[i], t) - e.midi_note * 100.0;
        const double limited = std::clamp(bend, -2048.0, 2047.0);
        clamped = clamped || limited != bend;
        r.pitch_bend_cents[p] = static_cast<int>(std::lround(limited));
      }
      if (clamped) {
        diag(PlanDiagnostic::Severity::Note, "render.pitch-bend-clamped",
             "the glide at '" + e.alias + "' spans more than the pitch curve can express and was limited", e);
      }
    }

    // Everything that changes the audio the resampler returns, and nothing that only changes where
    // it is placed (onset, preutterance, overlap): moving a note must not invalidate its render.
    std::string k = "lvce-render-key/1\n";
    k += "resampler=" + options.resampler_id + "\n";
    k += "sample_rate=" + std::to_string(options.sample_rate) + "\n";
    k += "sample=" + utf8(c.entry->sample_path.filename()) + "|" + fingerprint(c.entry->sample_path) + "\n";
    k += "alias=" + e.alias + "\n";
    k += "midi=" + std::to_string(r.midi_note) + "\n";
    k += "offset=" + num(r.offset_ms) + "\nconsonant=" + num(r.consonant_ms) + "\ncutoff=" + num(r.cutoff_ms) + "\n";
    k += "length=" + num(r.length_ms) + "\ntempo=" + num(r.tempo_bpm) + "\n";
    k += "velocity=" + num(r.velocity) + "\nvolume=" + num(r.volume) + "\nmodulation=" + num(r.modulation) + "\n";
    k += "flags=" + r.flags + "\nbend=";
    if (std::all_of(r.pitch_bend_cents.begin(), r.pitch_bend_cents.end(), [](int b) { return b == 0; })) {
      k += "flat/" + std::to_string(r.pitch_bend_cents.size());  // compact: a flat curve is just its length
    } else {
      for (const int b : r.pitch_bend_cents) k += std::to_string(b) + ",";
    }
    k += "\n";
    seg.key.hash = fnv1a(k);
    seg.key.canonical = std::move(k);

    min_start = std::min(min_start, seg.start_s);
    plan.end_s = std::max(plan.end_s, seg.end_s());
    plan.segments.push_back(std::move(seg));
  }
  plan.pre_roll_s = -min_start;
  return plan;
}

}  // namespace lvce::render
