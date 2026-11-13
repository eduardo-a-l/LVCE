#pragma once
// Adapters that run UTAU-style resampler / wavtool executables via run_process().
#include <lvce/render/backend.hpp>

namespace lvce::render {

class ExternalResampler final : public Resampler {
 public:
  explicit ExternalResampler(ExternalToolConfig config) : config_(std::move(config)) {}
  [[nodiscard]] BackendCapabilities capabilities() const override;
  // Deletes any stale output first, so "success but no file" is detected reliably.
  [[nodiscard]] std::expected<void, RenderError> resample(const ResamplerRequest& request,
                                                          std::stop_token stop = {}) override;

 private:
  ExternalToolConfig config_;
};

class ExternalWavtool final : public Wavtool {
 public:
  explicit ExternalWavtool(ExternalToolConfig config) : config_(std::move(config)) {}
  [[nodiscard]] BackendCapabilities capabilities() const override;
  // The output file legitimately pre-exists when appending, so only its existence and
  // non-zero size are checked afterwards.
  [[nodiscard]] std::expected<void, RenderError> append(const WavtoolRequest& request,
                                                        std::stop_token stop = {}) override;

 private:
  ExternalToolConfig config_;
};

}  // namespace lvce::render
