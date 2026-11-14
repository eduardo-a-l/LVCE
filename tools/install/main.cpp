// lvce_install: previews a singer archive and installs it into a new folder.
//
//   lvce_install ARCHIVE.zip DESTINATION_FOLDER [--names auto|utf8|cp932] [--keep-root] [--preview]
//
// Nothing is written until the whole archive has been checked. Exit status: 0 ok, 1 refused or
// failed, 2 bad usage.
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

#include <lvce/voicebank/install.hpp>

using namespace lvce::voicebank;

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

std::filesystem::path from_utf8(const std::string& s) {
  return std::filesystem::path(std::u8string(reinterpret_cast<const char8_t*>(s.data()), s.size()));
}

std::string to_utf8(const std::filesystem::path& p) {
  const auto u = p.u8string();
  return {reinterpret_cast<const char*>(u.data()), u.size()};
}

void usage() {
  std::cout << "usage: lvce_install ARCHIVE.zip DESTINATION_FOLDER [options]\n"
               "  --names auto|utf8|cp932   how to read file names that carry no Unicode information (default auto)\n"
               "  --keep-root               keep the archive's single top-level folder instead of stripping it\n"
               "  --preview                 only show what the archive contains; install nothing\n"
               "DESTINATION_FOLDER must not exist yet (or be empty); it is created for you.\n"
               "Exit status: 0 ok, 1 refused or failed, 2 usage error.\n";
}

const char* source_name(NameSource s) {
  switch (s) {
    case NameSource::Ascii: return "ASCII";
    case NameSource::UnicodeExtraField: return "Unicode field";
    case NameSource::Utf8Flag: return "UTF-8 flag";
    case NameSource::DetectedUtf8: return "detected UTF-8";
    case NameSource::DetectedCp932: return "detected CP932";
    case NameSource::ForcedUtf8: return "forced UTF-8";
    case NameSource::ForcedCp932: return "forced CP932";
    case NameSource::Undecodable: return "UNDECODABLE";
  }
  return "?";
}

std::string megabytes(std::uint64_t bytes) {
  const double mb = static_cast<double>(bytes) / (1024.0 * 1024.0);
  char buf[32];
  std::snprintf(buf, sizeof buf, "%.1f MB", mb);
  return buf;
}

}  // namespace

int main(int argc, char** argv) {
#ifdef _WIN32
  ::SetConsoleOutputCP(CP_UTF8);
#endif
  const auto args = utf8_args(argc, argv);
  std::vector<std::string> positional;
  ZipOpenOptions open_opt;
  InstallOptions install_opt;
  bool preview_only = false;
  for (std::size_t i = 1; i < args.size(); ++i) {
    const std::string& a = args[i];
    if (a == "--help" || a == "-h") {
      usage();
      return 0;
    } else if (a == "--names" && i + 1 < args.size()) {
      const std::string& v = args[++i];
      if (v == "auto") open_opt.names = NameEncoding::Auto;
      else if (v == "utf8") open_opt.names = NameEncoding::Utf8;
      else if (v == "cp932") open_opt.names = NameEncoding::Cp932;
      else {
        std::cerr << "--names must be auto, utf8 or cp932\n";
        return 2;
      }
    } else if (a == "--keep-root") {
      install_opt.strip_common_root = false;
    } else if (a == "--preview") {
      preview_only = true;
    } else if (!a.empty() && a[0] == '-') {
      std::cerr << "unknown option: " << a << "\n";
      usage();
      return 2;
    } else {
      positional.push_back(a);
    }
  }
  if (positional.empty() || (!preview_only && positional.size() != 2) || positional.size() > 2) {
    usage();
    return 2;
  }

  const auto archive_path = from_utf8(positional[0]);
  auto archive = ZipArchive::open(archive_path, open_opt);
  if (!archive) {
    std::cerr << "cannot read the archive: " << archive.error() << "\n";
    return 1;
  }
  const auto pv = make_preview(*archive);

  std::cout << "Archive : " << to_utf8(archive_path) << "\n"
            << "Contents: " << pv.file_count << " files, " << pv.directory_count << " folders, "
            << megabytes(pv.total_size) << " when extracted\n"
            << "Looks like a voicebank: " << (pv.looks_like_voicebank ? "yes" : "NO") << "\n";
  for (const auto& p : pv.oto_ini_paths) std::cout << "  oto.ini       " << p << "\n";
  if (pv.character_txt) std::cout << "  character.txt " << *pv.character_txt << "\n";
  if (pv.prefix_map) std::cout << "  prefix.map    " << *pv.prefix_map << "\n";
  std::cout << "  samples: " << pv.wav_count << " wav, " << pv.frq_count << " frq\n";
  if (!pv.common_root.empty()) std::cout << "  top-level folder: " << pv.common_root << "\n";
  std::cout << "Suggested folder name: " << suggested_folder_name(pv, to_utf8(archive_path.stem())) << "\n";

  // Names: show how they were read, and the alternatives when it is genuinely ambiguous.
  std::size_t by_source[8] = {};
  for (const auto& e : archive->entries()) ++by_source[static_cast<int>(e.name_source)];
  std::cout << "File names read as:";
  for (int s = 0; s < 8; ++s) {
    if (by_source[s]) std::cout << " " << by_source[s] << "x " << source_name(static_cast<NameSource>(s)) << ";";
  }
  std::cout << "\n";
  if (archive->names_ambiguous()) {
    std::cout << "NOTE: some names could be read as UTF-8 or CP932. Examples:\n";
    int shown = 0;
    for (const auto& e : archive->entries()) {
      if (shown >= 3) break;
      if (e.name_source != NameSource::DetectedUtf8 && e.name_source != NameSource::ForcedUtf8 &&
          e.name_source != NameSource::DetectedCp932 && e.name_source != NameSource::ForcedCp932) continue;
      const auto c = name_candidates(e.raw_name);
      if (c.utf8 && c.cp932 && *c.utf8 != *c.cp932) {
        std::cout << "  as UTF-8: " << *c.utf8 << "\n  as CP932: " << *c.cp932 << "\n";
        ++shown;
      }
    }
    std::cout << "  If the names above look wrong, rerun with --names utf8 or --names cp932.\n";
  }
  for (const auto& w : pv.warnings) std::cout << "warning: " << w << "\n";
  for (const auto& u : pv.unsafe_entries) {
    std::cout << "UNSAFE: " << archive->entries()[u.index].name << " (" << u.reason << ")\n";
  }

  if (preview_only) return 0;

  const auto destination = from_utf8(positional[1]);
  std::size_t last_percent = 101;
  install_opt.on_progress = [&](const InstallProgress& p) {
    const std::size_t percent = p.files_total ? p.files_done * 100 / p.files_total : 100;
    if (percent != last_percent && (percent % 10 == 0 || p.files_done == p.files_total)) {
      std::cout << "  " << p.files_done << "/" << p.files_total << " files (" << percent << "%)\n";
      last_percent = percent;
    }
  };
  std::cout << "\nInstalling into " << to_utf8(destination) << " ...\n";
  const auto result = install_zip(*archive, destination, install_opt);
  if (!result) {
    std::cout << "\nNOT INSTALLED: " << result.error().message << "\n";
    std::size_t shown = 0;
    for (const auto& d : result.error().details) {
      if (++shown > 20) {
        std::cout << "  ... and " << result.error().details.size() - 20 << " more\n";
        break;
      }
      std::cout << "  " << d << "\n";
    }
    std::cout << "Nothing was left behind.\n";
    return 1;
  }
  for (const auto& w : result->warnings) std::cout << "warning: " << w << "\n";
  std::cout << "\nInstalled " << result->files_written << " files (" << megabytes(result->bytes_written) << ") to "
            << to_utf8(result->installed_root) << "\n";
  return 0;
}
