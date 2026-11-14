// lvce_render_probe: renders one note of an installed voicebank through a real UTAU-style resampler
// and reports what happened. Use it to check whether a resampler works with LVCE's command-line
// contract, and to see exactly what was run.
//
//   lvce_render_probe --resampler PATH --bank FOLDER [--alias TEXT] [--note C4] [--length 500]
//                     [--flags TEXT] [--timeout 30000] [--work-dir FOLDER] [--keep-bank-name]
//
// Exit status: 0 = the tool behaved, 1 = problems were found, 2 = bad usage or setup failure.
#include <cstdlib>
#include <iomanip>
#include <iostream>
#include <string>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>
#endif

#include <lvce/core/note_name.hpp>
#include <lvce/render/resampler_probe.hpp>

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

std::filesystem::path path_from_utf8(const std::string& s) {
  return std::filesystem::path(std::u8string(reinterpret_cast<const char8_t*>(s.data()), s.size()));
}

std::string show(const std::filesystem::path& p) {
  const auto u = p.u8string();
  return {reinterpret_cast<const char*>(u.data()), u.size()};
}

void usage() {
  std::cout << "usage: lvce_render_probe --resampler PATH --bank FOLDER [options]\n"
               "  --alias TEXT        alias to render (default: the kana 'a', then 'a', then the first usable entry)\n"
               "  --note NAME         pitch, UTAU name such as C4 or A#3 (default C4)\n"
               "  --length MS         requested output length in ms (default 500)\n"
               "  --flags TEXT        resampler flags, passed through unchanged (default none)\n"
               "  --timeout MS        give up after this long (default 30000)\n"
               "  --work-dir FOLDER   keep all files in this folder instead of a temporary one\n"
               "  --keep-bank-name    give the resampler the sample's real (possibly non-ASCII) file name\n"
               "Exit status: 0 ok, 1 problems found, 2 usage or setup error.\n";
}

}  // namespace

int main(int argc, char** argv) {
#ifdef _WIN32
  ::SetConsoleOutputCP(CP_UTF8);
#endif
  const auto args = utf8_args(argc, argv);
  lvce::render::ResamplerProbeConfig cfg;
  bool have_resampler = false, have_bank = false;
  for (std::size_t i = 1; i < args.size(); ++i) {
    const std::string& a = args[i];
    const auto next = [&]() -> const std::string* { return i + 1 < args.size() ? &args[++i] : nullptr; };
    const std::string* v = nullptr;
    if (a == "--help" || a == "-h") {
      usage();
      return 0;
    } else if (a == "--resampler" && (v = next())) {
      cfg.resampler = path_from_utf8(*v);
      have_resampler = true;
    } else if (a == "--bank" && (v = next())) {
      cfg.bank = path_from_utf8(*v);
      have_bank = true;
    } else if (a == "--alias" && (v = next())) {
      cfg.alias = *v;
    } else if (a == "--note" && (v = next())) {
      const auto midi = lvce::core::parse_note_name(*v);
      if (!midi) {
        std::cerr << "unrecognized note '" << *v << "' (use e.g. C4 or A#3)\n";
        return 2;
      }
      cfg.midi_note = *midi;
    } else if (a == "--length" && (v = next())) {
      cfg.length_ms = std::atof(v->c_str());
    } else if (a == "--flags" && (v = next())) {
      cfg.flags = *v;
    } else if (a == "--timeout" && (v = next())) {
      cfg.timeout = std::chrono::milliseconds(std::atoll(v->c_str()));
    } else if (a == "--work-dir" && (v = next())) {
      cfg.work_dir = path_from_utf8(*v);
    } else if (a == "--keep-bank-name") {
      cfg.ascii_input_name = false;
    } else {
      std::cerr << "unknown or incomplete option: " << a << "\n";
      usage();
      return 2;
    }
  }
  if (!have_resampler || !have_bank) {
    usage();
    return 2;
  }

  const auto result = lvce::render::run_resampler_probe(cfg);
  if (!result) {
    std::cerr << "setup failed: " << result.error() << "\n";
    return 2;
  }
  const auto& r = *result;

  std::cout << "Resampler probe\n"
            << "  resampler : " << show(cfg.resampler) << "\n"
            << "  bank      : " << show(cfg.bank) << "\n"
            << "  alias     : " << r.alias << "  (sample " << show(r.sample.filename()) << ", offset " << r.offset_ms
            << " consonant " << r.consonant_ms << " cutoff " << r.cutoff_ms << ")\n"
            << "  note      : " << lvce::core::note_name(cfg.midi_note) << " (" << std::fixed << std::setprecision(1)
            << r.expected_f0_hz << " Hz), length " << cfg.length_ms << " ms, flags '" << cfg.flags << "'\n\n"
            << "Command run:\n  " << r.command_line << "\n\n";

  std::cout << "Result:\n  ";
  switch (r.process.status) {
    case lvce::render::ProcessStatus::Exited: std::cout << "exited with code " << r.process.exit_code; break;
    case lvce::render::ProcessStatus::TimedOut: std::cout << "timed out"; break;
    case lvce::render::ProcessStatus::Cancelled: std::cout << "cancelled"; break;
    case lvce::render::ProcessStatus::FailedToStart: std::cout << "could not start"; break;
  }
  std::cout << " after " << r.process.elapsed.count() << " ms\n";
  const auto trimmed = [](std::string t) {
    t = t.substr(0, 500);
    while (!t.empty() && (t.back() == '\n' || t.back() == '\r' || t.back() == ' ')) t.pop_back();
    return t;
  };
  if (!r.process.stdout_text.empty()) std::cout << "  stdout: " << trimmed(r.process.stdout_text) << "\n";
  if (!r.process.stderr_text.empty()) std::cout << "  stderr: " << trimmed(r.process.stderr_text) << "\n";

  if (r.wav) {
    const auto& w = *r.wav;
    std::cout << "\nOutput:\n  " << w.sample_rate << " Hz, " << w.channels << " ch, " << w.bits_per_sample
              << (w.is_float ? "-bit float, " : "-bit, ") << w.frames << " frames (" << w.duration_ms << " ms), peak "
              << std::setprecision(3) << w.peak << ", rms " << w.rms;
    if (w.f0_hz) std::cout << ", measured pitch " << std::setprecision(1) << *w.f0_hz << " Hz";
    std::cout << "\n";
  }

  std::cout << "\nVerdict: " << (r.ok() ? "OK" : "PROBLEMS FOUND") << "\n";
  for (const auto& p : r.problems) std::cout << "  ! " << p << "\n";
  for (const auto& n : r.notes) std::cout << "  - " << n << "\n";
  if (!r.ok() || cfg.work_dir) std::cout << "Work folder kept for inspection: " << show(r.work_dir) << "\n";
  return r.ok() ? 0 : 1;
}
