#include <lvce/render/external_tools.hpp>
#include <lvce/render/process.hpp>

#include <system_error>

namespace lvce::render {
namespace {

std::string tool_name(const std::filesystem::path& exe) {
  const auto u = exe.stem().u8string();
  return {reinterpret_cast<const char*>(u.data()), u.size()};
}

std::string excerpt(const std::string& s) {
  constexpr std::size_t kMax = 512;
  std::string e = s.substr(0, kMax);
  while (!e.empty() && (e.back() == '\n' || e.back() == '\r' || e.back() == ' ')) e.pop_back();
  return e;
}

bool has_output(const std::filesystem::path& p) {
  std::error_code ec;
  return std::filesystem::is_regular_file(p, ec) && std::filesystem::file_size(p, ec) > 0 && !ec;
}

std::expected<void, RenderError> run_tool(const ExternalToolConfig& cfg,
                                          std::vector<std::string> args,
                                          const std::filesystem::path& output, std::stop_token stop) {
  ProcessSpec spec;
  spec.executable = cfg.executable;
  spec.args = std::move(args);
  spec.timeout = cfg.timeout;
  const ProcessResult r = run_process(spec, std::move(stop));
  using Kind = RenderError::Kind;
  switch (r.status) {
    case ProcessStatus::FailedToStart:
      return std::unexpected(RenderError{Kind::NotStarted, r.error, -1, {}});
    case ProcessStatus::TimedOut:
      return std::unexpected(RenderError{Kind::TimedOut, "tool timed out", -1, excerpt(r.stderr_text)});
    case ProcessStatus::Cancelled:
      return std::unexpected(RenderError{Kind::Cancelled, "tool cancelled", -1, {}});
    case ProcessStatus::Exited:
      break;
  }
  if (r.exit_code != 0) {
    return std::unexpected(RenderError{Kind::ToolFailed,
                                       "tool exited with code " + std::to_string(r.exit_code),
                                       r.exit_code, excerpt(r.stderr_text)});
  }
  if (!has_output(output)) {
    return std::unexpected(RenderError{Kind::OutputMissing,
                                       "tool reported success but produced no output file", 0,
                                       excerpt(r.stderr_text)});
  }
  return {};
}

}  // namespace

BackendCapabilities ExternalResampler::capabilities() const {
  return {tool_name(config_.executable), false, config_.declared_flags};
}

std::expected<void, RenderError> ExternalResampler::resample(const ResamplerRequest& request,
                                                             std::stop_token stop) {
  auto args = resampler_args(request);
  if (!args) {
    return std::unexpected(RenderError{RenderError::Kind::InvalidRequest, args.error(), -1, {}});
  }
  std::error_code ec;
  std::filesystem::remove(request.output_wav, ec);  // never mistake a stale file for a result
  return run_tool(config_, std::move(*args), request.output_wav, std::move(stop));
}

BackendCapabilities ExternalWavtool::capabilities() const {
  return {tool_name(config_.executable), false, config_.declared_flags};
}

std::expected<void, RenderError> ExternalWavtool::append(const WavtoolRequest& request,
                                                         std::stop_token stop) {
  auto args = wavtool_args(request);
  if (!args) {
    return std::unexpected(RenderError{RenderError::Kind::InvalidRequest, args.error(), -1, {}});
  }
  return run_tool(config_, std::move(*args), request.output_wav, std::move(stop));
}

}  // namespace lvce::render
