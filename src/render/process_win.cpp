// Windows implementation of run_process.
#include <lvce/render/process.hpp>

#if defined(_WIN32)

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <optional>
#include <utility>

namespace lvce::render {
namespace {

using Clock = std::chrono::steady_clock;

class Handle {
 public:
  Handle() = default;
  explicit Handle(HANDLE h) noexcept : h_(h) {}
  Handle(const Handle&) = delete;
  Handle& operator=(const Handle&) = delete;
  Handle(Handle&& o) noexcept : h_(o.release()) {}
  Handle& operator=(Handle&& o) noexcept {
    if (this != &o) reset(o.release());
    return *this;
  }
  ~Handle() { reset(); }
  [[nodiscard]] HANDLE get() const noexcept { return h_; }
  [[nodiscard]] bool valid() const noexcept { return h_ != nullptr && h_ != INVALID_HANDLE_VALUE; }
  HANDLE release() noexcept {
    HANDLE h = h_;
    h_ = nullptr;
    return h;
  }
  void reset(HANDLE h = nullptr) noexcept {
    if (valid()) ::CloseHandle(h_);
    h_ = h;
  }

 private:
  HANDLE h_ = nullptr;
};

bool widen(const std::string& s, std::wstring& out) {
  out.clear();
  if (s.empty()) return true;
  const int n = ::MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(),
                                      static_cast<int>(s.size()), nullptr, 0);
  if (n <= 0) return false;
  out.resize(static_cast<std::size_t>(n));
  return ::MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(),
                               static_cast<int>(s.size()), out.data(), n) == n;
}

// Quotes one argument following the CommandLineToArgvW / MSVCRT parsing rules.
void append_quoted(std::wstring& cmd, const std::wstring& arg) {
  if (!arg.empty() && arg.find_first_of(L" \t\n\v\"") == std::wstring::npos) {
    cmd += arg;
    return;
  }
  cmd += L'"';
  for (std::size_t i = 0;; ++i) {
    std::size_t backslashes = 0;
    while (i < arg.size() && arg[i] == L'\\') {
      ++backslashes;
      ++i;
    }
    if (i == arg.size()) {
      cmd.append(backslashes * 2, L'\\');  // backslashes before the closing quote
      break;
    }
    if (arg[i] == L'"') {
      cmd.append(backslashes * 2 + 1, L'\\');
      cmd += L'"';
    } else {
      cmd.append(backslashes, L'\\');
      cmd += arg[i];
    }
  }
  cmd += L'"';
}

std::string win_error(const char* what, DWORD code) {
  return std::string(what) + " failed (Windows error " + std::to_string(code) + ")";
}

// Reads what is currently available. Returns false once the write end has been closed.
bool drain(HANDLE h, std::string& dst, std::size_t cap, bool& truncated) {
  char buf[4096];
  for (;;) {
    DWORD avail = 0;
    if (!::PeekNamedPipe(h, nullptr, 0, nullptr, &avail, nullptr)) return false;  // broken pipe: EOF
    if (avail == 0) return true;
    DWORD got = 0;
    const DWORD want = std::min<DWORD>(avail, sizeof buf);
    if (!::ReadFile(h, buf, want, &got, nullptr) || got == 0) return false;
    if (dst.size() < cap) {
      const std::size_t keep = std::min<std::size_t>(got, cap - dst.size());
      dst.append(buf, keep);
      if (keep < got) truncated = true;
    } else {
      truncated = true;
    }
  }
}

}  // namespace

ProcessResult run_process(const ProcessSpec& spec, std::stop_token stop) {
  ProcessResult result;
  const auto started = Clock::now();
  const auto finish = [&](ProcessResult&& r) {
    r.elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - started);
    return std::move(r);
  };
  const auto fail = [&](std::string msg) {
    result.status = ProcessStatus::FailedToStart;
    result.error = std::move(msg);
    return finish(std::move(result));
  };

  if (spec.executable.empty()) return fail("empty executable path");

  std::wstring cmd;
  append_quoted(cmd, spec.executable.wstring());
  for (const auto& a : spec.args) {
    std::wstring w;
    if (!widen(a, w)) return fail("argument is not valid UTF-8");
    cmd += L' ';
    append_quoted(cmd, w);
  }

  SECURITY_ATTRIBUTES sa{};
  sa.nLength = sizeof sa;
  sa.bInheritHandle = TRUE;

  Handle out_r, out_w, err_r, err_w;
  HANDLE h1 = nullptr, h2 = nullptr;
  if (!::CreatePipe(&h1, &h2, &sa, 0)) return fail(win_error("CreatePipe", ::GetLastError()));
  out_r.reset(h1);
  out_w.reset(h2);
  if (!::CreatePipe(&h1, &h2, &sa, 0)) return fail(win_error("CreatePipe", ::GetLastError()));
  err_r.reset(h1);
  err_w.reset(h2);
  ::SetHandleInformation(out_r.get(), HANDLE_FLAG_INHERIT, 0);
  ::SetHandleInformation(err_r.get(), HANDLE_FLAG_INHERIT, 0);

  Handle nul(::CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
  if (!nul.valid()) return fail(win_error("open NUL", ::GetLastError()));

  // Kill-on-close job so the whole process tree dies with a timeout/cancel or if we crash.
  Handle job(::CreateJobObjectW(nullptr, nullptr));
  if (job.valid()) {
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION info{};
    info.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    ::SetInformationJobObject(job.get(), JobObjectExtendedLimitInformation, &info, sizeof info);
  }

  STARTUPINFOW si{};
  si.cb = sizeof si;
  si.dwFlags = STARTF_USESTDHANDLES;
  si.hStdInput = nul.get();
  si.hStdOutput = out_w.get();
  si.hStdError = err_w.get();

  std::wstring cwd;
  if (!spec.working_directory.empty()) cwd = spec.working_directory.wstring();

  PROCESS_INFORMATION pi{};
  if (!::CreateProcessW(spec.executable.c_str(), cmd.data(), nullptr, nullptr, TRUE,
                        CREATE_NO_WINDOW | CREATE_SUSPENDED, nullptr,
                        cwd.empty() ? nullptr : cwd.c_str(), &si, &pi)) {
    return fail("could not start '" + spec.executable.string() + "': " +
                win_error("CreateProcessW", ::GetLastError()));
  }
  Handle process(pi.hProcess), thread(pi.hThread);
  if (job.valid()) ::AssignProcessToJobObject(job.get(), process.get());
  ::ResumeThread(thread.get());

  // Close our copies of the child's ends so EOF is observable.
  out_w.reset();
  err_w.reset();
  nul.reset();

  bool out_open = true, err_open = true, exited = false;
  std::optional<ProcessStatus> forced;
  Clock::time_point drain_deadline{};
  constexpr auto kDrainGrace = std::chrono::milliseconds(200);

  for (;;) {
    if (out_open) out_open = drain(out_r.get(), result.stdout_text, spec.max_capture_bytes, result.output_truncated);
    if (err_open) err_open = drain(err_r.get(), result.stderr_text, spec.max_capture_bytes, result.output_truncated);

    const DWORD w = ::WaitForSingleObject(process.get(), 10);
    const auto now = Clock::now();
    if (w == WAIT_OBJECT_0 && !exited) {
      exited = true;
      drain_deadline = now + kDrainGrace;
    }
    if (!exited && !forced) {
      if (stop.stop_requested()) {
        forced = ProcessStatus::Cancelled;
      } else if (spec.timeout.count() > 0 && now - started >= spec.timeout) {
        forced = ProcessStatus::TimedOut;
      }
      if (forced) {
        if (job.valid()) {
          ::TerminateJobObject(job.get(), 1);
        } else {
          ::TerminateProcess(process.get(), 1);
        }
      }
    }
    if (exited && ((!out_open && !err_open) || now >= drain_deadline)) break;
  }

  if (forced) {
    result.status = *forced;
  } else {
    result.status = ProcessStatus::Exited;
    DWORD code = 0;
    if (::GetExitCodeProcess(process.get(), &code)) result.exit_code = static_cast<int>(code);
  }
  // Descendants still holding the pipes after the child exited are terminated with the job
  // when `job` is closed (KILL_ON_JOB_CLOSE).
  return finish(std::move(result));
}

}  // namespace lvce::render

#endif  // _WIN32
