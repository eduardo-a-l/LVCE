#pragma once
// Backend-neutral rendering interfaces (spec 3.4, 6.1). Resampler, wavtool and integrated
// renderer are separate roles; one implementation may provide several of them, and none may
// be assumed to launch a process per note.
#include <expected>
#include <optional>
#include <stop_token>
#include <string>
#include <vector>

#include <lvce/render/utau_cli.hpp>

namespace lvce::render {

struct RenderError {
  enum class Kind {
    InvalidRequest,  // rejected before anything was launched
    NotStarted,      // the backend could not be started
    ToolFailed,      // the backend ran and reported failure
    TimedOut,
    Cancelled,
    OutputMissing    // the backend reported success but produced no usable output
  };
  Kind kind = Kind::ToolFailed;
  std::string message;
  int exit_code = -1;           // external backends only, when known
  // Diagnostic text from the tool: its stderr, or its stdout when stderr is empty (many tools,
  // e.g. moresampler, report errors on stdout).
  std::string stderr_excerpt;
};

// What a backend says it can do. Unknown is not the same as unsupported, hence the optional.
struct BackendCapabilities {
  std::string name;
  bool in_process = false;
  std::optional<std::vector<std::string>> supported_flags;  // nullopt: not declared
};

class Resampler {
 public:
  virtual ~Resampler() = default;
  [[nodiscard]] virtual BackendCapabilities capabilities() const = 0;
  // Renders one note's samples to request.output_wav. Blocking; never call from the audio thread.
  [[nodiscard]] virtual std::expected<void, RenderError> resample(const ResamplerRequest& request,
                                                                  std::stop_token stop = {}) = 0;
};

class Wavtool {
 public:
  virtual ~Wavtool() = default;
  [[nodiscard]] virtual BackendCapabilities capabilities() const = 0;
  // Appends a rendered segment to request.output_wav.
  [[nodiscard]] virtual std::expected<void, RenderError> append(const WavtoolRequest& request,
                                                                std::stop_token stop = {}) = 0;
};

// Provisional: a renderer that performs several synthesis stages itself. The request shape will
// be revisited once Worldline / integrated renderers have been investigated (spec 6.2).
struct IntegratedNote {
  ResamplerRequest sample;
  WavtoolRequest join;
};
struct IntegratedRenderRequest {
  std::filesystem::path output_wav;
  std::vector<IntegratedNote> notes;
};

class IntegratedRenderer {
 public:
  virtual ~IntegratedRenderer() = default;
  [[nodiscard]] virtual BackendCapabilities capabilities() const = 0;
  [[nodiscard]] virtual std::expected<void, RenderError> render(
      const IntegratedRenderRequest& request, std::stop_token stop = {}) = 0;
};

}  // namespace lvce::render
