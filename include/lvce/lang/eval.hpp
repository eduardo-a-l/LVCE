#pragma once
// Evaluation (spec 10.5-10.7): runs an analyzed program and produces a core::Project. Loops,
// functions and patterns are expanded HERE, before anything reaches playback; nothing in this
// layer runs in the audio callback.
//
// Timeline model: a part is a sequential timeline; `note` and `rest` advance a cursor. The parts
// and sections of a track are laid out one after another; tracks all start at tick 0 and run in
// parallel. A duration is a fraction of a whole note (1920 ticks) and must land on a tick.
//
// Event identity: a note with @id("n") is identified by that name plus its generation path (loop
// iteration indices), prefixed by the @id names of enclosing containers, calls and loops
// ("chorus/n"); any other note by its source node plus the generation path. See docs/LANGUAGE.md.
//
// Runtime errors stop the current top-level statement (other tracks still evaluate); a limit or a
// cancellation stops everything. Whatever was built before the stop is still returned.
#include <cstdint>
#include <stop_token>
#include <string>
#include <vector>

#include <lvce/core/model.hpp>
#include <lvce/lang/ast.hpp>
#include <lvce/lang/sema.hpp>
#include <lvce/lang/source.hpp>

namespace lvce::lang {

// Bounds on runaway programs (spec 10.7). Hitting one is an error, never a hang.
struct EvalLimits {
  std::uint64_t max_steps = 5'000'000;  // executed statements, loop iterations and calls
  std::uint32_t max_call_depth = 128;
  std::uint64_t max_events = 1'000'000;
  std::uint64_t max_list_length = 1'000'000;
};

struct EvalOptions {
  std::string file;          // project-relative source path recorded in provenance
  std::string project_name;
  EvalLimits limits;
  std::stop_token stop;      // cooperative cancellation (checked every few hundred steps)
};

struct EvalResult {
  core::Project project;
  std::vector<Diagnostic> diagnostics;  // codes start with "eval."
  bool completed = true;                // false if a limit or a cancellation stopped evaluation
};

// `sema` must be the analysis of `program` and must contain no errors; otherwise nothing is
// evaluated and a single "eval.invalid-program" diagnostic is returned.
[[nodiscard]] EvalResult evaluate(const Program& program, const SemanticResult& sema, const EvalOptions& options = {});

}  // namespace lvce::lang
