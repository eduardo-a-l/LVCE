// lvce_render: render an LVCE song to a WAV file.
//
//   lvce_render SONG.lvce --bank VOICEBANK_FOLDER --out SONG.wav [options]
//
//   --resampler PATH|tone  UTAU-style resampler executable, or "tone" for the built-in sine-tone
//                          backend (no voicebank samples are used: it checks timing and pitch only)
//   --cache FOLDER         render cache (default: <temp>/lvce-cache); kept between runs
//   --stage-dir FOLDER     ASCII-only folder for copies of samples with non-ASCII paths (some
//                          resamplers cannot open those); default <cache>/stage
//   --phonemizer ID        default ja-cv          --track NAME   render only this track (repeatable)
//   --jobs N               parallel renders       --timeout MS   per-segment limit (default 30000)
//   --sample-rate HZ       default 44100          --channels 1|2 default 1
//   --gain-db DB           default 0              --format 16|24|32f   default 16
//   --flags TEXT           resampler flags        --resampler-id TEXT  override the cache identity
//   --portamento MS        glide between touching notes (default 80; 0 = off)
//   --trim-pre-roll        drop audio before time zero (cuts the first consonant)
//   --clear-cache          empty the cache first
//   --play                 play the result (--out is then optional); Ctrl+C stops
//   --loop                 with --play, repeat until Ctrl+C
//   --watch                play, and re-render and swap in the song each time it is saved (implies
//                          --play); a version with errors is reported and the last good one stays
//
// Exit codes: 0 ok, 1 bad usage / compile error / cannot load, 2 rendered but incomplete
// (some segment failed or the run was interrupted).
#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stop_token>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>
#endif

#include <lvce/audio/live.hpp>
#include <lvce/audio/player.hpp>
#include <lvce/lang/compile.hpp>
#include <lvce/render/audio_io.hpp>
#include <lvce/render/cache.hpp>
#include <lvce/render/external_tools.hpp>
#include <lvce/render/render_project.hpp>
#include <lvce/voicebank/library.hpp>
#include <lvce/render/sample_staging.hpp>
#include <lvce/render/tone_resampler.hpp>
#include <lvce/voicebank/loader.hpp>

#include <functional>
#include <optional>

namespace fs = std::filesystem;
namespace render = lvce::render;
namespace lang = lvce::lang;

namespace {

std::vector<std::string> utf8_args(int argc, char** argv) {
#ifdef _WIN32
  (void)argc;
  (void)argv;
  std::vector<std::string> out;
  int n = 0;
  LPWSTR* w = ::CommandLineToArgvW(::GetCommandLineW(), &n);
  for (int i = 0; w && i < n; ++i) {
    const int len = ::WideCharToMultiByte(CP_UTF8, 0, w[i], -1, nullptr, 0, nullptr, nullptr);
    std::string s(static_cast<std::size_t>(len > 0 ? len - 1 : 0), '\0');
    if (len > 1) ::WideCharToMultiByte(CP_UTF8, 0, w[i], -1, s.data(), len, nullptr, nullptr);
    out.push_back(std::move(s));
  }
  if (w) ::LocalFree(w);
  return out;
#else
  return {argv, argv + argc};
#endif
}

fs::path path_from_utf8(const std::string& s) {
  return fs::path(std::u8string(reinterpret_cast<const char8_t*>(s.data()), s.size()));
}
std::string utf8(const fs::path& p) {
  const auto u = p.u8string();
  return std::string(u.begin(), u.end());
}

std::stop_source g_stop;
extern "C" void on_interrupt(int) { g_stop.request_stop(); }  // request_stop is async-signal-safe in practice

void usage() {
  std::cerr << "usage: lvce_render SONG.lvce --bank FOLDER (--out OUT.wav | --play | --watch) [--loop] [--resampler PATH|tone] [--cache FOLDER]\n"
               "       [--stage-dir FOLDER] [--phonemizer ja-cv] [--track NAME]... [--jobs N] [--timeout MS]\n"
               "       [--sample-rate HZ] [--channels 1|2] [--gain-db DB] [--format 16|24|32f] [--flags TEXT]\n"
               "       [--resampler-id TEXT] [--portamento MS] [--trim-pre-roll] [--clear-cache]\n";
}

std::string tool_identity(const fs::path& exe) {
  std::error_code ec;
  const auto size = fs::file_size(exe, ec);
  const auto mtime = fs::last_write_time(exe, ec);
  return utf8(exe.filename()) + "|" + std::to_string(ec ? 0 : size) + "|" +
         std::to_string(static_cast<long long>(mtime.time_since_epoch().count()));
}

std::unique_ptr<lvce::audio::AudioDevice> open_output(lvce::audio::Player& player, std::uint32_t sample_rate) {
  std::string why = "this build has no audio backend (PortAudio was not found when it was configured)";
  for (auto* make : {&lvce::audio::make_portaudio_device, &lvce::audio::make_rtaudio_device}) {
    auto device = make();
    if (!device) continue;
    lvce::audio::StreamConfig cfg;
    cfg.sample_rate = sample_rate;
    cfg.channels = 2;
    cfg.frames_per_buffer = 512;
    auto ok = device->open(cfg, player.callback());
    if (ok) ok = device->start();
    if (ok) return device;
    why = std::string(device->backend_name()) + ": " + ok.error();
  }
  std::cerr << "cannot play: " << why << "\n";
  return nullptr;
}

// What --watch needs to turn a saved file into new audio.
struct Version {
  std::shared_ptr<const lvce::audio::Clip> clip;
  std::uint64_t zero = 0;  // frame of musical time zero
};
using Rebuild = std::function<std::optional<Version>(const std::string& source)>;

Version make_version(const render::AudioBuffer& audio, double pre_roll_s) {
  auto clip = std::make_shared<lvce::audio::Clip>();
  clip->channels = audio.channels;
  clip->samples.assign(audio.samples.begin(), audio.samples.end());
  return {std::move(clip), static_cast<std::uint64_t>(std::max(0.0, pre_roll_s) * audio.sample_rate + 0.5)};
}

// Plays until the end (or forever with `loop` or a watcher), or until Ctrl+C.
bool play(Version current, std::uint32_t sample_rate, bool loop, lvce::audio::SourceWatcher* watcher, const Rebuild& rebuild) {
  using namespace std::chrono_literals;
  lvce::audio::Player player;
  if (loop) player.set_loop(0, current.clip->frames());
  player.set_clip(current.clip);
  const auto device = open_output(player, sample_rate);  // declared after, so closed before, the player
  if (!device) return false;
  std::cerr << "playing" << (loop ? " in a loop" : "") << (watcher ? ", watching the song for changes" : "") << " (Ctrl+C stops)\n";
  player.play();
  auto next_poll = std::chrono::steady_clock::now();
  while ((watcher || !player.finished()) && !g_stop.stop_requested()) {
    std::this_thread::sleep_for(20ms);
    player.collect();
    if (!watcher || std::chrono::steady_clock::now() < next_poll) continue;
    next_poll = std::chrono::steady_clock::now() + 200ms;
    const auto source = watcher->poll();
    if (!source) continue;
    std::cerr << "change saved, rendering...\n";
    auto next = rebuild(*source);
    if (g_stop.stop_requested()) break;
    if (!next) {
      std::cerr << "still playing the last good version\n";
      continue;
    }
    lvce::audio::swap_clip(player, next->clip, {current.zero, next->zero, loop}, [] { std::this_thread::sleep_for(2ms); });
    current = std::move(*next);
    std::cerr << "now playing the new version\n";
  }
  player.pause();  // fades out after Ctrl+C
  const double latency_ms = device->reported_output_latency_ms().value_or(100.0);
  std::this_thread::sleep_for(std::chrono::milliseconds(static_cast<long long>(latency_ms) + 100));
  device->stop();
  device->close();
  return true;
}

std::string read_problem(const fs::path& path) {
  std::error_code ec;
  const auto full = fs::absolute(path, ec);
  const std::string shown = utf8(ec ? path : full);
  if (!fs::exists(path, ec)) return "there is no file at " + shown;
  if (fs::is_directory(path, ec)) return shown + " is a folder, not a song file";
  return "cannot open " + shown + " (check its permissions)";
}

const char* sev(lang::Severity s) {
  switch (s) {
    case lang::Severity::Error: return "error";
    case lang::Severity::Warning: return "warning";
    case lang::Severity::Note: return "note";
  }
  return "?";
}

}  // namespace

int main(int argc, char** argv) {
#ifdef _WIN32
  ::SetConsoleOutputCP(CP_UTF8);
#endif
  const auto args = utf8_args(argc, argv);
  std::string song_arg, bank_arg, out_arg, resampler_arg = "tone", cache_arg, stage_arg, resampler_id_arg;
  render::SongRenderOptions opt;
  opt.plan.sample_rate = 44100;
  long long timeout_ms = 30000;
  std::string format = "16";
  bool trim_pre_roll = false, clear_cache = false, want_play = false, loop = false, watch = false;

  for (std::size_t i = 1; i < args.size(); ++i) {
    const std::string& a = args[i];
    const auto next = [&]() -> const std::string* { return i + 1 < args.size() ? &args[++i] : nullptr; };
    const std::string* v = nullptr;
    if (a == "--bank" && (v = next())) bank_arg = *v;
    else if (a == "--out" && (v = next())) out_arg = *v;
    else if (a == "--resampler" && (v = next())) resampler_arg = *v;
    else if (a == "--cache" && (v = next())) cache_arg = *v;
    else if (a == "--stage-dir" && (v = next())) stage_arg = *v;
    else if (a == "--phonemizer" && (v = next())) opt.phonemizer_id = *v;
    else if (a == "--track" && (v = next())) opt.only_tracks.push_back(*v);
    else if (a == "--jobs" && (v = next())) opt.exec.jobs = static_cast<unsigned>(std::max(0, std::atoi(v->c_str())));
    else if (a == "--timeout" && (v = next())) timeout_ms = std::atoll(v->c_str());
    else if (a == "--sample-rate" && (v = next())) opt.mix.sample_rate = static_cast<std::uint32_t>(std::max(8000, std::atoi(v->c_str())));
    else if (a == "--channels" && (v = next())) opt.mix.channels = static_cast<std::uint16_t>(std::atoi(v->c_str()) == 2 ? 2 : 1);
    else if (a == "--gain-db" && (v = next())) opt.mix.gain_db = std::atof(v->c_str());
    else if (a == "--format" && (v = next())) format = *v;
    else if (a == "--flags" && (v = next())) opt.plan.flags = *v;
    else if (a == "--portamento" && (v = next())) opt.plan.portamento_ms = std::clamp(std::atof(v->c_str()), 0.0, 1000.0);
    else if (a == "--resampler-id" && (v = next())) resampler_id_arg = *v;
    else if (a == "--trim-pre-roll") trim_pre_roll = true;
    else if (a == "--clear-cache") clear_cache = true;
    else if (a == "--play") want_play = true;
    else if (a == "--loop") loop = true;
    else if (a == "--watch") watch = want_play = true;
    else if (!a.empty() && a[0] != '-' && song_arg.empty()) song_arg = a;
    else {
      std::cerr << "unknown or incomplete option: " << a << "\n";
      usage();
      return 1;
    }
  }
  if (song_arg.empty() || bank_arg.empty() || (out_arg.empty() && !want_play) || (loop && !want_play)) {
    usage();
    return 1;
  }
  opt.mix.sample_rate = std::max<std::uint32_t>(opt.mix.sample_rate, 8000);
  opt.plan.sample_rate = static_cast<int>(opt.mix.sample_rate);
  render::WavSampleFormat wav_format = render::WavSampleFormat::Pcm16;
  if (format == "24") wav_format = render::WavSampleFormat::Pcm24;
  else if (format == "32f") wav_format = render::WavSampleFormat::Float32;
  else if (format != "16") {
    std::cerr << "--format must be 16, 24 or 32f\n";
    return 1;
  }

  // 1. The song.
  std::ifstream in(path_from_utf8(song_arg), std::ios::binary);
  if (!in || fs::is_directory(path_from_utf8(song_arg))) {
    std::cerr << read_problem(path_from_utf8(song_arg)) << "\n";
    return 1;
  }
  const std::string source((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  // Returns nothing, after printing why, if the song cannot be rendered.
  const auto compile = [&](const std::string& text) -> std::optional<lvce::core::Project> {
    lang::EvalOptions eval_opt;
    eval_opt.file = song_arg;
    auto song = lang::compile(text, eval_opt);
    for (const auto& d : song.diagnostics) {
      std::cerr << song_arg << ":" << d.span.line << ":" << d.span.column << ": " << sev(d.severity) << ": " << d.message << " [" << d.code << "]\n";
    }
    if (song.has_errors()) {
      std::cerr << "the song has errors; nothing was rendered\n";
      return std::nullopt;
    }
    if (!song.completed) std::cerr << "warning: evaluation was cut short by a limit; the song may be incomplete\n";
    if (song.project.tracks.empty()) {
      std::cerr << "the song has no tracks\n";
      return std::nullopt;
    }
    return std::move(song.project);
  };
  auto project = compile(source);
  if (!project) return 1;

  // 2. The voicebank.
  const auto bank = lvce::voicebank::load_voicebank(path_from_utf8(bank_arg));
  if (!bank) {
    std::cerr << "cannot load the voicebank at " << bank_arg << "\n";
    return 1;
  }
  // voice("name") picks a neighbour of the chosen bank.
  fs::path chosen = fs::absolute(path_from_utf8(bank_arg)).lexically_normal();
  if (!chosen.has_filename()) chosen = chosen.parent_path();
  lvce::voicebank::Library voices(chosen.parent_path());
  opt.voices = [&voices](const std::string& name) { return voices.get(name); };

  // 3. Backend and cache.
  const fs::path cache_dir = cache_arg.empty() ? fs::temp_directory_path() / "lvce-cache" : path_from_utf8(cache_arg);
  render::RenderCache cache(render::CacheConfig{cache_dir});
  if (clear_cache) cache.clear();
  std::unique_ptr<render::Resampler> resampler;
  std::string identity;
  if (resampler_arg == "tone") {
    resampler = std::make_unique<render::ToneResampler>(opt.mix.sample_rate);
    identity = "tone/" + std::to_string(opt.mix.sample_rate);
  } else {
    render::ExternalToolConfig cfg;
    cfg.executable = path_from_utf8(resampler_arg);
    cfg.timeout = std::chrono::milliseconds(timeout_ms);
    const fs::path stage = stage_arg.empty() ? cache_dir / "stage" : path_from_utf8(stage_arg);
    if (!render::SampleStaging::is_ascii_path(stage)) {
      std::cerr << "note: the staging folder " << utf8(stage)
                << " is not ASCII-only, so samples with non-ASCII paths cannot be staged for resamplers that need it.\n"
                   "      Pass --stage-dir with an ASCII path (for example C:\\lvce-stage) if rendering fails with an unreadable-input error.\n";
    } else {
      cfg.staging = std::make_shared<render::SampleStaging>(stage);
    }
    std::error_code ec;
    if (!fs::exists(cfg.executable, ec)) {
      std::cerr << "resampler not found: " << resampler_arg << "\n";
      return 1;
    }
    identity = tool_identity(cfg.executable);
    resampler = std::make_unique<render::ExternalResampler>(std::move(cfg));
  }
  opt.plan.resampler_id = resampler_id_arg.empty() ? identity : resampler_id_arg;
  opt.exec.on_progress = [](const render::ExecProgress& p) {
    std::fprintf(stderr, "\r  rendering %zu/%zu ", p.done, p.total);
    std::fflush(stderr);
  };

  // 4. Render.
  std::signal(SIGINT, on_interrupt);
  const auto render_song = [&](const lvce::core::Project& p) {
    auto result = render::render_project(p, *bank, *resampler, cache, opt, g_stop.get_token());
    std::fprintf(stderr, "\r                          \r");
    for (const auto& d : result.diagnostics) {
      const char* s = d.severity == render::SongDiagnostic::Severity::Error ? "error" : d.severity == render::SongDiagnostic::Severity::Warning ? "warning" : "note";
      std::cerr << s << ": " << d.message << " [" << d.stage << " " << d.code << (d.track.empty() ? "" : ", track " + d.track) << "]\n";
    }
    if (trim_pre_roll && result.pre_roll_s > 0) {
      const auto skip = static_cast<std::size_t>(result.pre_roll_s * result.audio.sample_rate) * result.audio.channels;
      if (skip < result.audio.samples.size()) result.audio.samples.erase(result.audio.samples.begin(), result.audio.samples.begin() + static_cast<std::ptrdiff_t>(skip));
    }
    return result;
  };
  const auto started = std::chrono::steady_clock::now();
  auto result = render_song(*project);
  const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
  if (result.audio.frames() == 0) {
    std::cerr << "nothing to write: no audio was produced\n";
    return 2;
  }

  // 5. Write.
  if (!out_arg.empty()) {
    if (const auto w = render::write_wav_file(path_from_utf8(out_arg), result.audio, wav_format); !w) {
      std::cerr << "cannot write " << out_arg << ": " << w.error() << "\n";
      return 1;
    }
    std::printf("wrote %s: %.2f s, %u Hz, %u channel%s, peak %.3f\n", out_arg.c_str(), result.audio.duration_s(), result.audio.sample_rate,
                result.audio.channels, result.audio.channels == 1 ? "" : "s", result.peak);
  }
  std::printf("segments: %zu (%zu rendered, %zu cached, %zu failed, %zu cancelled) in %.1f s; time zero is %.3f s into the file%s\n",
              result.segments, result.rendered, result.cached, result.failed, result.cancelled, seconds, trim_pre_roll ? 0.0 : result.pre_roll_s,
              trim_pre_roll ? " (pre-roll trimmed)" : "");
  std::fflush(stdout);
  if (want_play && !g_stop.stop_requested()) {
    const Rebuild rebuild = [&](const std::string& text) -> std::optional<Version> {
      const auto p = compile(text);
      if (!p) return std::nullopt;
      const auto next = render_song(*p);
      // A version with failed segments would have holes: keep the last good one instead.
      if (next.audio.frames() == 0 || !next.complete()) return std::nullopt;
      if (!out_arg.empty()) {
        if (const auto w = render::write_wav_file(path_from_utf8(out_arg), next.audio, wav_format); !w) {
          std::cerr << "cannot write " << out_arg << ": " << w.error() << "\n";
        }
      }
      std::fprintf(stderr, "segments: %zu (%zu rendered, %zu cached)\n", next.segments, next.rendered, next.cached);
      return make_version(next.audio, trim_pre_roll ? 0.0 : next.pre_roll_s);
    };
    std::optional<lvce::audio::SourceWatcher> watcher;
    if (watch) watcher.emplace(path_from_utf8(song_arg), source);
    if (!play(make_version(result.audio, trim_pre_roll ? 0.0 : result.pre_roll_s), result.audio.sample_rate, loop,
              watcher ? &*watcher : nullptr, rebuild)) {
      return 1;
    }
  }
  return result.complete() ? 0 : 2;
}
