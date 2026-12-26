#include <algorithm>
#include <lvce/app/session.hpp>

#include <chrono>
#include <system_error>
#include <utility>

#include <lvce/lang/compile.hpp>
#include <lvce/render/audio_io.hpp>
#include <lvce/render/external_tools.hpp>
#include <lvce/render/render_project.hpp>
#include <lvce/render/sample_staging.hpp>
#include <lvce/render/tone_resampler.hpp>
#include <lvce/voicebank/library.hpp>
#include <lvce/voicebank/loader.hpp>

namespace lvce::app {
namespace fs = std::filesystem;

struct Session::Impl {
  voicebank::Voicebank bank;
  std::unique_ptr<render::Resampler> resampler;
  render::RenderCache cache;
  render::SongRenderOptions options;
  std::unique_ptr<voicebank::Library> voices{};  // the chosen bank's neighbours
};

namespace {
std::string utf8(const fs::path& p) {
  const auto u = p.u8string();
  return std::string(u.begin(), u.end());
}
// Cache identity of an external tool: a replaced program must not reuse old renders.
std::string tool_identity(const fs::path& exe) {
  std::error_code ec;
  const auto size = fs::file_size(exe, ec);
  const auto mtime = fs::last_write_time(exe, ec);
  return utf8(exe.filename()) + "|" + std::to_string(ec ? 0 : size) + "|" +
         std::to_string(static_cast<long long>(mtime.time_since_epoch().count()));
}
}  // namespace

std::expected<void, std::string> export_wav(const audio::Clip& clip, const fs::path& path) {
  render::AudioBuffer audio;
  audio.sample_rate = Session::kSampleRate;
  audio.channels = static_cast<decltype(audio.channels)>(clip.channels);
  audio.samples.assign(clip.samples.begin(), clip.samples.end());
  return render::write_wav_file(path, audio, render::WavSampleFormat::Pcm16);
}

Session::Session(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
Session::~Session() = default;

std::expected<std::unique_ptr<Session>, std::string> Session::open(const SessionSettings& settings) {
  std::error_code ec;
  if (settings.bank.empty() || !fs::is_directory(settings.bank, ec)) {
    return std::unexpected("choose a voicebank folder (there is none at '" + utf8(settings.bank) + "')");
  }
  auto bank = voicebank::load_voicebank(settings.bank);
  if (!bank) return std::unexpected("cannot load the voicebank: " + bank.error());

  const fs::path work = settings.work_dir.empty() ? fs::temp_directory_path(ec) / "lvce-cache" : settings.work_dir;
  std::unique_ptr<render::Resampler> resampler;
  std::string identity;
  if (settings.resampler.empty()) {
    resampler = std::make_unique<render::ToneResampler>(kSampleRate);
    identity = "tone/" + std::to_string(kSampleRate);
  } else {
    if (!fs::is_regular_file(settings.resampler, ec)) {
      return std::unexpected("there is no resampler at '" + utf8(settings.resampler) + "'");
    }
    render::ExternalToolConfig cfg;
    cfg.executable = settings.resampler;
    cfg.timeout = std::chrono::seconds(30);
    const fs::path stage = work / "stage";
    if (render::SampleStaging::is_ascii_path(stage)) cfg.staging = std::make_shared<render::SampleStaging>(stage);
    identity = tool_identity(cfg.executable);
    resampler = std::make_unique<render::ExternalResampler>(std::move(cfg));
  }

  auto impl = std::unique_ptr<Impl>(
      new Impl{std::move(*bank), std::move(resampler), render::RenderCache(render::CacheConfig{work}), {}});
  impl->options.plan.sample_rate = static_cast<int>(kSampleRate);
  impl->options.plan.resampler_id = identity;
  impl->options.mix.sample_rate = kSampleRate;
  fs::path chosen = fs::absolute(settings.bank, ec).lexically_normal();
  if (!chosen.has_filename()) chosen = chosen.parent_path();  // a trailing separator
  impl->voices = std::make_unique<voicebank::Library>(chosen.parent_path());
  impl->options.voices = [library = impl->voices.get()](const std::string& name) { return library->get(name); };
  return std::unique_ptr<Session>(new Session(std::move(impl)));
}

namespace {

// Points a message at the place in the source where its note is written.
void locate(const core::Project& project, const core::EventIdentity& note, Message& m) {
  for (const auto& track : project.tracks) {
    for (const auto& part : track.parts) {
      for (const auto& n : part.notes) {
        if (!(n.identity == note)) continue;
        m.line = n.provenance.location.line;
        m.column = n.provenance.location.column;
        return;
      }
    }
  }
}

}  // namespace

Check check_source(const std::string& source) {
  lang::EvalOptions eval;
  eval.limits.max_steps = 200'000;  // this runs on the interface thread; Play allows far more
  const auto song = lang::compile(source, eval);
  Check out;
  if (!song.completed) {
    out.finished = false;
    return out;
  }
  for (const auto& d : song.diagnostics) {
    if (d.severity != lang::Severity::Error) continue;
    out.errors.push_back({Message::Severity::Error, d.message, d.span.line, d.span.column});
  }
  if (!song.has_errors()) out.outline = outline_of(song.project);
  return out;
}

bool can_start_playing(double ready_s, double total_s, double elapsed_s) {
  // A few seconds in hand, and the rest (at the rate so far, with a margin) done before we get there.
  if (ready_s < 3.0) return false;
  const double remaining = elapsed_s * std::max(0.0, total_s - ready_s) / ready_s;
  return remaining * 1.3 + 0.5 < ready_s;
}

Build Session::build(const std::string& source, const std::string& file_name, std::stop_token stop,
                     const std::function<void(Progress)>& on_progress) {
  Build out;
  lang::EvalOptions eval;
  eval.file = file_name;
  eval.stop = stop;
  const auto song = lang::compile(source, eval);
  for (const auto& d : song.diagnostics) {
    Message m;
    m.severity = d.severity == lang::Severity::Error     ? Message::Severity::Error
                 : d.severity == lang::Severity::Warning ? Message::Severity::Warning
                                                         : Message::Severity::Note;
    m.text = d.message;
    m.line = d.span.line;
    m.column = d.span.column;
    out.messages.push_back(std::move(m));
  }
  if (song.has_errors() || stop.stop_requested()) return out;
  if (song.project.tracks.empty()) {
    out.messages.push_back({Message::Severity::Error, "the song has no tracks"});
    return out;
  }

  out.outline = outline_of(song.project);

  const auto clip_of = [](const render::AudioBuffer& audio, double pre_roll_s, Build& into) {
    auto clip = std::make_shared<audio::Clip>();
    clip->channels = audio.channels;
    clip->samples.assign(audio.samples.begin(), audio.samples.end());
    into.clip = std::move(clip);
    into.zero = static_cast<std::uint64_t>(pre_roll_s * audio.sample_rate + 0.5);
  };
  render::SongRenderOptions options = impl_->options;
  if (on_progress) {
    options.on_partial = [&](render::PartialRender partial) {
      Progress progress;
      progress.build.outline = out.outline;
      clip_of(partial.audio, partial.pre_roll_s, progress.build);
      progress.ready_s = partial.ready_s;
      progress.total_s = partial.total_s;
      on_progress(std::move(progress));
    };
  }
  auto result = render::render_project(song.project, impl_->bank, *impl_->resampler, impl_->cache, options, stop);
  for (const auto& d : result.diagnostics) {
    const auto severity = d.severity == render::SongDiagnostic::Severity::Error     ? Message::Severity::Error
                          : d.severity == render::SongDiagnostic::Severity::Warning ? Message::Severity::Warning
                                                                                    : Message::Severity::Note;
    Message m{severity, d.message};
    if (d.note) locate(song.project, *d.note, m);
    // A note written once but sung often (a loop, a pattern) is reported once.
    const auto same = [&m](const Message& o) { return o.line == m.line && o.column == m.column && o.text == m.text; };
    if (std::none_of(out.messages.begin(), out.messages.end(), same)) out.messages.push_back(std::move(m));
  }
  out.rendered = result.rendered;
  out.cached = result.cached;
  out.complete = result.complete();
  if (result.audio.frames() == 0) return out;
  clip_of(result.audio, result.pre_roll_s, out);
  return out;
}

}  // namespace lvce::app
