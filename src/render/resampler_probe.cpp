#include <lvce/render/resampler_probe.hpp>

#include <chrono>
#include <cmath>
#include <fstream>
#include <iterator>
#include <system_error>

#include <lvce/core/note_name.hpp>
#include <lvce/render/utau_cli.hpp>
#include <lvce/voicebank/loader.hpp>

namespace lvce::render {
namespace fs = std::filesystem;

namespace {

std::string utf8(const fs::path& p) {
  const auto u = p.u8string();
  return {reinterpret_cast<const char*>(u.data()), u.size()};
}

std::string quote_for_display(const std::string& s) {
  bool plain = !s.empty();
  for (const char c : s) {
    if (c == ' ' || c == '"' || c == '\t' || static_cast<unsigned char>(c) >= 0x80) plain = false;
  }
  if (plain) return s;
  std::string out = "\"";
  for (const char c : s) {
    if (c == '"') out += '\\';
    out += c;
  }
  return out + '"';
}

// The last meaningful part of a tool's stdout, flattened to one line.
std::string tail(std::string s, std::size_t max = 300) {
  while (!s.empty() && (s.back() == '\n' || s.back() == '\r' || s.back() == ' ')) s.pop_back();
  if (s.size() > max) s = s.substr(s.size() - max);
  for (char& c : s) {
    if (c == '\n' || c == '\r') c = '|';
  }
  return s;
}

std::string excerpt(const std::string& s, std::size_t max = 300) {
  std::string e = s.substr(0, max);
  while (!e.empty() && (e.back() == '\n' || e.back() == '\r' || e.back() == ' ')) e.pop_back();
  return e;
}

}  // namespace

std::expected<ResamplerProbeReport, std::string> run_resampler_probe(const ResamplerProbeConfig& cfg) {
  auto vb = voicebank::load_voicebank(cfg.bank);
  if (!vb) return std::unexpected("cannot load voicebank: " + vb.error());

  ResamplerProbeReport rep;

  // --- choose the entry to render ---
  const voicebank::ResolvedEntry* entry = nullptr;
  const auto first_usable = [&](const std::vector<voicebank::AliasRef>& refs) -> const voicebank::ResolvedEntry* {
    for (const auto& r : refs) {
      if (vb->at(r).sample_exists) return &vb->at(r);
    }
    return nullptr;
  };
  if (cfg.alias) {
    const auto res = vb->resolve(cfg.midi_note, *cfg.alias);
    entry = first_usable(*res.refs);
    if (!entry) return std::unexpected("alias '" + *cfg.alias + "' has no usable sample in this voicebank");
  } else {
    for (const char* candidate : {"\xE3\x81\x82", "a"}) {
      const auto res = vb->resolve(cfg.midi_note, candidate);
      if ((entry = first_usable(*res.refs))) break;
    }
    if (!entry) {
      for (const auto& file : vb->oto_files) {
        for (const auto& e : file.entries) {
          if (e.sample_exists) {
            entry = &e;
            break;
          }
        }
        if (entry) break;
      }
    }
    if (!entry) return std::unexpected("the voicebank has no entry whose sample file exists");
  }
  rep.alias = entry->oto.alias;
  rep.sample = entry->sample_path;
  rep.offset_ms = entry->oto.offset;
  rep.consonant_ms = entry->oto.consonant;
  rep.cutoff_ms = entry->oto.cutoff;
  rep.expected_f0_hz = midi_to_hz(cfg.midi_note);

  // --- private work folder with a copy of the sample (and its .frq, if any) ---
  std::error_code ec;
  fs::path work;
  if (cfg.work_dir) {
    work = *cfg.work_dir;
  } else {
    work = fs::temp_directory_path() /
           ("lvce_probe_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
  }
  fs::create_directories(work, ec);
  if (ec) return std::unexpected("cannot create work folder " + work.string() + ": " + ec.message());
  rep.work_dir = work;

  const fs::path in_name = cfg.ascii_input_name ? fs::path("input.wav") : entry->sample_path.filename();
  const fs::path input = work / in_name;
  fs::copy_file(entry->sample_path, input, fs::copy_options::overwrite_existing, ec);
  if (ec) return std::unexpected("cannot copy the sample: " + ec.message());
  // UTAU stores frequency data as "<name without .wav>_wav.frq" next to the sample.
  fs::path frq_src = entry->sample_path;
  frq_src.replace_extension();
  frq_src += "_wav.frq";
  if (fs::exists(frq_src, ec)) {
    fs::path frq_dst = input;
    frq_dst.replace_extension();
    frq_dst += "_wav.frq";
    fs::copy_file(frq_src, frq_dst, fs::copy_options::overwrite_existing, ec);
  }

  rep.output = work / "output.wav";
  fs::remove(rep.output, ec);

  ResamplerRequest req;
  req.input_wav = input;
  req.output_wav = rep.output;
  req.midi_note = cfg.midi_note;
  req.flags = cfg.flags;
  req.offset_ms = entry->oto.offset;
  req.length_ms = cfg.length_ms;
  req.consonant_ms = entry->oto.consonant;
  req.cutoff_ms = entry->oto.cutoff;
  req.pitch_bend_cents = cfg.pitch_bend_cents;
  auto args = resampler_args(req);
  if (!args) return std::unexpected("invalid probe request: " + args.error());
  rep.args = std::move(*args);

  rep.command_line = quote_for_display(utf8(cfg.resampler));
  for (const auto& a : rep.args) rep.command_line += " " + quote_for_display(a);

  // --- run it ---
  ProcessSpec spec;
  spec.executable = cfg.resampler;
  spec.args = rep.args;
  spec.working_directory = work;
  spec.timeout = cfg.timeout;
  rep.process = run_process(spec);

  const auto& p = rep.process;
  switch (p.status) {
    case ProcessStatus::FailedToStart:
      rep.problems.push_back("the resampler could not be started: " + p.error);
      break;
    case ProcessStatus::TimedOut:
      rep.problems.push_back("the resampler did not finish within " + std::to_string(cfg.timeout.count()) + " ms");
      break;
    case ProcessStatus::Cancelled:
      rep.problems.push_back("the run was cancelled");
      break;
    case ProcessStatus::Exited:
      if (p.exit_code != 0) {
        rep.problems.push_back("the resampler exited with code " + std::to_string(p.exit_code) +
                               (!p.stderr_text.empty() ? ": " + excerpt(p.stderr_text)
                                 : p.stdout_text.empty() ? "" : " (stdout ends: " + tail(p.stdout_text) + ")"));
      }
      break;
  }

  // --- judge the output ---
  const bool ran = p.status == ProcessStatus::Exited;
  std::string bytes;
  if (ran) {
    std::ifstream f(rep.output, std::ios::binary);
    if (f) bytes.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
    if (bytes.empty()) {
      if (p.exit_code == 0) rep.problems.push_back("the resampler reported success but wrote no output file");
    } else if (auto wav = analyze_wav(bytes)) {
      rep.wav = *wav;
    } else {
      rep.problems.push_back("the output file is not usable audio: " + wav.error());
    }
  }
  if (rep.wav) {
    const WavInfo& w = *rep.wav;
    if (w.frames == 0) {
      rep.problems.push_back("the output contains no audio frames");
    } else if (w.peak < 0.001) {
      rep.problems.push_back("the output is silent");
    }
    if (w.data_truncated) rep.notes.push_back("the output's data chunk claims more bytes than the file holds");
    if (w.frames > 0) {
      const double diff = std::abs(w.duration_ms - cfg.length_ms);
      if (diff > 50.0 && diff > 0.25 * cfg.length_ms) {
        rep.notes.push_back("output is " + std::to_string(static_cast<long>(std::lround(w.duration_ms))) + " ms but " +
                            std::to_string(static_cast<long>(std::lround(cfg.length_ms))) + " ms was requested");
      }
      if (w.peak >= 0.999) rep.notes.push_back("the output reaches full scale (possible clipping)");
      if (w.f0_hz) {
        const double ratio = *w.f0_hz / rep.expected_f0_hz;
        if (std::abs(ratio - 1.0) > 0.03) {
          const char* kind = std::abs(ratio - 2.0) < 0.06 ? " (about an octave high)"
                             : std::abs(ratio - 0.5) < 0.03 ? " (about an octave low)" : "";
          rep.notes.push_back("measured pitch " + std::to_string(static_cast<long>(std::lround(*w.f0_hz))) + " Hz differs from the requested " +
                              std::to_string(static_cast<long>(std::lround(rep.expected_f0_hz))) + " Hz" + kind);
        }
      } else if (w.frames > 0) {
        rep.notes.push_back("pitch could not be measured (too short, noisy or unvoiced)");
      }
    }
  }

  // A clean pass leaves nothing behind unless the caller chose the folder; failures keep it.
  if (rep.ok() && !cfg.work_dir) {
    std::error_code rm;
    fs::remove_all(work, rm);
  }
  return rep;
}

}  // namespace lvce::render
