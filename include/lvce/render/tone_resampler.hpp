#pragma once
// A built-in, in-process "resampler" that renders a sine tone at the requested pitch instead of
// resampling a voicebank sample. It exists to verify the pipeline end to end without any UTAU
// tool: timing, pitch, placement, crossfades, caching and mixing can all be checked, and heard, with
// it. It is deterministic. It is NOT a voice: it ignores the input sample entirely.
//
//  * the tone ramps up linearly over `consonant_ms` (a stand-in for the consonant), so the full-level
//    part begins around the sample's preutterance point;
//  * like real resamplers it returns slightly MORE audio than requested (default +22 ms);
//  * it honours `volume`, writes 16-bit mono at the configured rate, and checks cancellation.
#include <lvce/render/backend.hpp>

namespace lvce::render {

class ToneResampler final : public Resampler {
 public:
  explicit ToneResampler(std::uint32_t sample_rate = 44100, double extra_ms = 22.0) : rate_(sample_rate), extra_ms_(extra_ms) {}
  [[nodiscard]] BackendCapabilities capabilities() const override;
  [[nodiscard]] std::expected<void, RenderError> resample(const ResamplerRequest& request, std::stop_token stop = {}) override;

 private:
  std::uint32_t rate_;
  double extra_ms_;
};

}  // namespace lvce::render
