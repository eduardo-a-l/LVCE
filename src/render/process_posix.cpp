// POSIX implementation of run_process (Linux, macOS, BSD).
#include <lvce/render/process.hpp>

#if !defined(_WIN32)

#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <optional>
#include <system_error>
#include <utility>

namespace lvce::render {
namespace {

using Clock = std::chrono::steady_clock;

class Fd {
 public:
  Fd() = default;
  explicit Fd(int fd) noexcept : fd_(fd) {}
  Fd(const Fd&) = delete;
  Fd& operator=(const Fd&) = delete;
  Fd(Fd&& o) noexcept : fd_(o.release()) {}
  Fd& operator=(Fd&& o) noexcept {
    if (this != &o) reset(o.release());
    return *this;
  }
  ~Fd() { reset(); }
  [[nodiscard]] int get() const noexcept { return fd_; }
  int release() noexcept {
    const int fd = fd_;
    fd_ = -1;
    return fd;
  }
  void reset(int fd = -1) noexcept {
    if (fd_ >= 0) ::close(fd_);
    fd_ = fd;
  }

 private:
  int fd_ = -1;
};

struct Pipe {
  Fd read_end, write_end;
};

// Both ends are close-on-exec; the child re-enables inheritance only on the fds it dup2()s.
bool make_pipe(Pipe& p) {
  int fds[2];
#if defined(__linux__)
  if (::pipe2(fds, O_CLOEXEC) != 0) return false;
#else
  if (::pipe(fds) != 0) return false;
  ::fcntl(fds[0], F_SETFD, FD_CLOEXEC);
  ::fcntl(fds[1], F_SETFD, FD_CLOEXEC);
#endif
  p.read_end.reset(fds[0]);
  p.write_end.reset(fds[1]);
  return true;
}

bool set_nonblocking(int fd) {
  const int flags = ::fcntl(fd, F_GETFL, 0);
  return flags >= 0 && ::fcntl(fd, F_SETFL, flags | O_NONBLOCK) == 0;
}

// Reads everything currently available. Returns false once the stream is finished.
bool drain(int fd, std::string& dst, std::size_t cap, bool& truncated) {
  char buf[4096];
  for (;;) {
    const ssize_t r = ::read(fd, buf, sizeof buf);
    if (r > 0) {
      const auto n = static_cast<std::size_t>(r);
      if (dst.size() < cap) {
        const std::size_t keep = std::min(n, cap - dst.size());
        dst.append(buf, keep);
        if (keep < n) truncated = true;
      } else {
        truncated = true;  // discard, but keep reading so the child never blocks
      }
      continue;
    }
    if (r == 0) return false;
    if (errno == EINTR) continue;
    if (errno == EAGAIN || errno == EWOULDBLOCK) return true;
    return false;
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

  // Everything the child needs is prepared before fork(): only async-signal-safe calls may
  // run between fork() and exec() in a multithreaded process.
  // A relative executable path means "relative to the caller's working directory", which is not
  // where the child will be (it may chdir before exec). Resolve it here, in the parent.
  std::error_code abs_ec;
  // (The runner never searches PATH, so a bare name is relative to the caller too.)
  const std::filesystem::path exe_path =
      spec.executable.empty() ? spec.executable : std::filesystem::absolute(spec.executable, abs_ec);
  const std::string exe = (abs_ec ? spec.executable : exe_path).string();
  const std::string cwd = spec.working_directory.string();
  std::vector<std::string> arg_storage;
  arg_storage.reserve(spec.args.size() + 1);
  arg_storage.push_back(exe);
  for (const auto& a : spec.args) arg_storage.push_back(a);
  std::vector<char*> argv;
  argv.reserve(arg_storage.size() + 1);
  for (auto& a : arg_storage) argv.push_back(a.data());
  argv.push_back(nullptr);

  if (exe.empty()) return fail("empty executable path");

  Pipe out, err, status_pipe;
  if (!make_pipe(out) || !make_pipe(err) || !make_pipe(status_pipe)) {
    return fail(std::string("pipe failed: ") + std::strerror(errno));
  }
  Fd dev_null(::open("/dev/null", O_RDONLY | O_CLOEXEC));
  if (dev_null.get() < 0) return fail(std::string("open /dev/null failed: ") + std::strerror(errno));

  const pid_t pid = ::fork();
  if (pid < 0) return fail(std::string("fork failed: ") + std::strerror(errno));

  if (pid == 0) {
    // Child. Own process group so a kill reaches any descendants.
    ::setpgid(0, 0);
    int e = 0;
    if (!cwd.empty() && ::chdir(cwd.c_str()) != 0) {
      e = errno;
    } else if (::dup2(dev_null.get(), 0) < 0 || ::dup2(out.write_end.get(), 1) < 0 ||
               ::dup2(err.write_end.get(), 2) < 0) {
      e = errno;
    } else {
      ::execv(exe.c_str(), argv.data());
      e = errno;
    }
    // Report the failure through the close-on-exec status pipe (closed by a successful exec).
    const ssize_t ignored = ::write(status_pipe.write_end.get(), &e, sizeof e);
    (void)ignored;
    ::_exit(127);
  }

  // Parent. Also set the group from this side to close the race with the child's setpgid.
  ::setpgid(pid, pid);
  out.write_end.reset();
  err.write_end.reset();
  status_pipe.write_end.reset();

  // Blocks only until the child execs (pipe closes) or fails (child writes errno).
  int child_errno = 0;
  ssize_t got;
  do {
    got = ::read(status_pipe.read_end.get(), &child_errno, sizeof child_errno);
  } while (got < 0 && errno == EINTR);
  if (got == static_cast<ssize_t>(sizeof child_errno)) {
    int ws = 0;
    while (::waitpid(pid, &ws, 0) < 0 && errno == EINTR) {
    }
    return fail("could not start '" + exe + "': " + std::strerror(child_errno));
  }

  set_nonblocking(out.read_end.get());
  set_nonblocking(err.read_end.get());

  bool out_open = true, err_open = true, exited = false;
  int wait_status = 0;
  std::optional<ProcessStatus> forced;
  Clock::time_point drain_deadline{};
  constexpr auto kDrainGrace = std::chrono::milliseconds(200);

  for (;;) {
    pollfd fds[2];
    nfds_t n = 0;
    if (out_open) fds[n++] = {out.read_end.get(), POLLIN, 0};
    if (err_open) fds[n++] = {err.read_end.get(), POLLIN, 0};
    const int rc = ::poll(fds, n, 20);  // n == 0 just sleeps
    if (rc < 0 && errno != EINTR) break;

    if (out_open) out_open = drain(out.read_end.get(), result.stdout_text, spec.max_capture_bytes, result.output_truncated);
    if (err_open) err_open = drain(err.read_end.get(), result.stderr_text, spec.max_capture_bytes, result.output_truncated);

    const auto now = Clock::now();
    if (!exited) {
      const pid_t w = ::waitpid(pid, &wait_status, WNOHANG);
      if (w == pid) {
        exited = true;
        drain_deadline = now + kDrainGrace;
      } else if (w < 0 && errno != EINTR) {
        exited = true;  // child vanished; nothing more to wait for
        wait_status = 0;
        drain_deadline = now;
      }
    }
    if (!exited && !forced) {
      if (stop.stop_requested()) {
        forced = ProcessStatus::Cancelled;
      } else if (spec.timeout.count() > 0 && now - started >= spec.timeout) {
        forced = ProcessStatus::TimedOut;
      }
      if (forced) ::kill(-pid, SIGKILL);
    }
    if (exited && ((!out_open && !err_open) || now >= drain_deadline)) break;
  }

  if (forced) {
    result.status = *forced;
  } else {
    result.status = ProcessStatus::Exited;
    if (WIFEXITED(wait_status)) {
      result.exit_code = WEXITSTATUS(wait_status);
    } else if (WIFSIGNALED(wait_status)) {
      result.exit_code = 128 + WTERMSIG(wait_status);
    }
  }
  // A pipe still open after the child exited means a descendant outlived it and still holds
  // the write end. That also proves the process group still exists, so signalling it cannot
  // hit a recycled pid. Terminate such stragglers rather than leak them.
  if (!forced && (out_open || err_open)) ::kill(-pid, SIGKILL);
  return finish(std::move(result));
}

}  // namespace lvce::render

#endif  // !_WIN32
