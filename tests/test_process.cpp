#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <filesystem>
#include <lvce/render/process.hpp>
#include <stop_token>
#include <string>
#include <thread>

using namespace lvce::render;
using namespace std::chrono_literals;

namespace {

ProcessSpec tool(std::vector<std::string> args) {
  ProcessSpec s;
  s.executable = LVCE_FAKE_TOOL_PATH;
  s.args = std::move(args);
  s.timeout = 30s;  // safety net so a regression can never hang the test run
  return s;
}

}  // namespace

TEST_CASE("process: captures stdout and exit code", "[process]") {
  const auto r = run_process(tool({"echo", "hello", "world"}));
  REQUIRE(r.status == ProcessStatus::Exited);
  CHECK(r.exit_code == 0);
  CHECK(r.stdout_text == "hello world");
  CHECK(r.stderr_text.empty());
  CHECK(r.succeeded());
}

TEST_CASE("process: non-zero exit code is reported, not an error status", "[process]") {
  const auto r = run_process(tool({"exit", "7"}));
  REQUIRE(r.status == ProcessStatus::Exited);
  CHECK(r.exit_code == 7);
  CHECK_FALSE(r.succeeded());
}

TEST_CASE("process: stdout and stderr are captured separately", "[process]") {
  const auto r = run_process(tool({"err", "oops"}));
  REQUIRE(r.succeeded());
  CHECK(r.stdout_text.empty());
  CHECK(r.stderr_text == "oops");
}

TEST_CASE("process: arguments are passed verbatim, including UTF-8 and quoting hazards",
          "[process]") {
  // "ｘか" (full-width x + hiragana ka) is the kind of alias found in real voicebanks.
  const std::string wide_alias = "\xEF\xBD\x98\xE3\x81\x8B";
  const auto r = run_process(
      tool({"args", "a b", "say \"hi\"", wide_alias, "trailing\\", "two\\\\", "", "plain"}));
  REQUIRE(r.succeeded());
  CHECK(r.stdout_text ==
        "a b\nsay \"hi\"\n" + wide_alias + "\ntrailing\\\ntwo\\\\\n\nplain\n");
}

TEST_CASE("process: stdin is closed so a reader sees EOF immediately", "[process]") {
  const auto r = run_process(tool({"stdin-eof"}));
  REQUIRE(r.succeeded());
  CHECK(r.stdout_text == "0");
}

TEST_CASE("process: working directory is honored", "[process]") {
  const auto dir = std::filesystem::temp_directory_path();
  auto spec = tool({"cwd"});
  spec.working_directory = dir;
  const auto r = run_process(spec);
  REQUIRE(r.succeeded());
  CHECK(std::filesystem::equivalent(std::filesystem::path(r.stdout_text), dir));
}

TEST_CASE("process: timeout kills the child", "[process]") {
  auto spec = tool({"sleep", "20000"});
  spec.timeout = 200ms;
  const auto r = run_process(spec);
  CHECK(r.status == ProcessStatus::TimedOut);
  CHECK(r.elapsed >= 150ms);
  CHECK(r.elapsed < 10s);
  CHECK_FALSE(r.succeeded());
}

TEST_CASE("process: cancellation kills the child", "[process]") {
  std::stop_source source;
  std::thread canceller([&] {
    std::this_thread::sleep_for(150ms);
    source.request_stop();
  });
  const auto r = run_process(tool({"sleep", "20000"}), source.get_token());
  canceller.join();
  CHECK(r.status == ProcessStatus::Cancelled);
  CHECK(r.elapsed < 10s);
}

TEST_CASE("process: an already-cancelled token stops the child promptly", "[process]") {
  std::stop_source source;
  source.request_stop();
  const auto r = run_process(tool({"sleep", "20000"}), source.get_token());
  CHECK(r.status == ProcessStatus::Cancelled);
  CHECK(r.elapsed < 10s);
}

TEST_CASE("process: output beyond the cap is truncated without deadlock", "[process]") {
  auto spec = tool({"spam", "2000000"});
  spec.max_capture_bytes = 1024;
  const auto r = run_process(spec);
  REQUIRE(r.succeeded());
  CHECK(r.stdout_text.size() == 1024);
  CHECK(r.output_truncated);
}

TEST_CASE("process: a missing executable reports FailedToStart", "[process]") {
  ProcessSpec spec;
  spec.executable = std::filesystem::temp_directory_path() / "lvce-no-such-tool-xyz";
  const auto r = run_process(spec);
  CHECK(r.status == ProcessStatus::FailedToStart);
  CHECK_FALSE(r.error.empty());
  CHECK_FALSE(r.succeeded());
}

TEST_CASE("process: an empty executable path is rejected", "[process]") {
  const auto r = run_process(ProcessSpec{});
  CHECK(r.status == ProcessStatus::FailedToStart);
}

TEST_CASE("process: a relative executable path is resolved against the caller, not the child's cwd", "[process]") {
  // The child runs in another directory; a relative path must still find the executable.
  std::error_code ec;
  const auto rel = std::filesystem::relative(LVCE_FAKE_TOOL_PATH, std::filesystem::current_path(), ec);
  if (ec || rel.empty() || rel.is_absolute()) SKIP("no relative path to the helper from here");
  ProcessSpec spec;
  spec.executable = rel;
  spec.args = {"echo", "found"};
  spec.working_directory = std::filesystem::temp_directory_path();
  spec.timeout = 30s;
  const auto r = run_process(spec);
  REQUIRE(r.status == ProcessStatus::Exited);
  CHECK(r.stdout_text == "found");
}
