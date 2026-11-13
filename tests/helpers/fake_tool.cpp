// Deterministic helper executable for process-runner tests. Not shipped.
//   echo <text...>   write the arguments, space-joined, to stdout
//   args <a...>      write each argument on its own line (UTF-8)
//   exit <n>         exit with code n
//   err <text>       write text to stderr
//   sleep <ms>       sleep, then exit 0
//   spam <bytes>     write that many 'x' bytes to stdout
//   cwd              write the current directory to stdout
//   stdin-eof        read stdin to EOF; write the byte count
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <thread>
#include <vector>

#if defined(_WIN32)
#include <fcntl.h>
#include <io.h>
#include <windows.h>
#include <shellapi.h>
#endif

namespace {

std::vector<std::string> utf8_args(int argc, char** argv) {
#if defined(_WIN32)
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

}  // namespace

int main(int argc, char** argv) {
#if defined(_WIN32)
  _setmode(_fileno(stdout), _O_BINARY);  // no LF -> CRLF translation
  _setmode(_fileno(stderr), _O_BINARY);
  _setmode(_fileno(stdin), _O_BINARY);
#endif
  const auto args = utf8_args(argc, argv);
  if (args.size() < 2) return 64;
  const std::string& mode = args[1];

  if (mode == "echo") {
    for (std::size_t i = 2; i < args.size(); ++i) {
      if (i > 2) std::fputc(' ', stdout);
      std::fputs(args[i].c_str(), stdout);
    }
    return 0;
  }
  if (mode == "args") {
    for (std::size_t i = 2; i < args.size(); ++i) {
      std::fputs(args[i].c_str(), stdout);
      std::fputc('\n', stdout);
    }
    return 0;
  }
  if (mode == "exit") return args.size() > 2 ? std::atoi(args[2].c_str()) : 0;
  if (mode == "err") {
    if (args.size() > 2) std::fputs(args[2].c_str(), stderr);
    return 0;
  }
  if (mode == "sleep") {
    std::this_thread::sleep_for(std::chrono::milliseconds(args.size() > 2 ? std::atoi(args[2].c_str()) : 0));
    return 0;
  }
  if (mode == "spam") {
    long long left = args.size() > 2 ? std::atoll(args[2].c_str()) : 0;
    const std::string chunk(4096, 'x');
    while (left > 0) {
      const auto n = static_cast<std::size_t>(left < 4096 ? left : 4096);
      std::fwrite(chunk.data(), 1, n, stdout);
      left -= static_cast<long long>(n);
    }
    return 0;
  }
  if (mode == "cwd") {
    std::fputs(std::filesystem::current_path().string().c_str(), stdout);
    return 0;
  }
  if (mode == "stdin-eof") {
    std::size_t total = 0;
    char buf[256];
    while (const auto got = std::fread(buf, 1, sizeof buf, stdin)) total += got;
    std::fputs(std::to_string(total).c_str(), stdout);
    return 0;
  }
  return 65;
}
