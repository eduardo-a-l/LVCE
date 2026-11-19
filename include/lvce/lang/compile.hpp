#pragma once
// The whole pipeline in one call: lex, parse, analyze, evaluate.
#include <string_view>
#include <vector>

#include <lvce/core/model.hpp>
#include <lvce/lang/ast.hpp>
#include <lvce/lang/eval.hpp>
#include <lvce/lang/sema.hpp>
#include <lvce/lang/source.hpp>

namespace lvce::lang {

struct CompileResult {
  Program program;       // the syntax tree (owned here so node ids in `sema` stay valid)
  SemanticResult sema;
  core::Project project;  // empty if parsing or analysis found errors
  // Lexer, parser, semantic and evaluation diagnostics, in that order.
  std::vector<Diagnostic> diagnostics;
  bool evaluated = false;  // evaluation ran (there were no syntax or semantic errors)
  bool completed = true;   // evaluation was not cut short by a limit or cancellation

  [[nodiscard]] bool has_errors() const noexcept;
};

[[nodiscard]] CompileResult compile(std::string_view source, const EvalOptions& options = {});

}  // namespace lvce::lang
