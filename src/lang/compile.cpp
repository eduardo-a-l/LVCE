#include <lvce/lang/compile.hpp>

#include <lvce/lang/parser.hpp>

namespace lvce::lang {

bool CompileResult::has_errors() const noexcept {
  for (const auto& d : diagnostics) {
    if (d.severity == Severity::Error) return true;
  }
  return false;
}

CompileResult compile(std::string_view source, const EvalOptions& options) {
  CompileResult out;
  ParseResult parsed = parse(source);
  const bool syntax_errors = parsed.has_errors();
  out.program = std::move(parsed.program);
  out.diagnostics = std::move(parsed.diagnostics);

  // Analysis runs even on a tree with syntax errors (it is built for that), so the editor gets
  // semantic feedback while the user is mid-edit; evaluation needs a clean program.
  out.sema = analyze(out.program);
  for (auto& d : out.sema.diagnostics) out.diagnostics.push_back(d);
  if (syntax_errors || out.sema.has_errors()) return out;

  EvalResult ev = evaluate(out.program, out.sema, options);
  out.project = std::move(ev.project);
  out.evaluated = true;
  out.completed = ev.completed;
  for (auto& d : ev.diagnostics) out.diagnostics.push_back(std::move(d));
  return out;
}

}  // namespace lvce::lang
