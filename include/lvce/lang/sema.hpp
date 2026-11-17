#pragma once
// Semantic analysis (spec 10.4): scopes, name resolution, type checking, placement rules and
// musical validation (durations, pitches, tempo, meter). It never throws; problems become
// diagnostics, and an expression whose type could not be determined gets Type::Unknown, which
// silences follow-on errors.
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include <lvce/lang/ast.hpp>
#include <lvce/lang/source.hpp>

namespace lvce::lang {

struct Type {
  enum class Kind : std::uint8_t { Unknown, Unit, Bool, Int, Ratio, Float, String, Note, Range, List };
  Kind kind = Kind::Unknown;
  std::shared_ptr<const Type> element;  // List only

  [[nodiscard]] static Type of(Kind k) { return Type{k, nullptr}; }
  [[nodiscard]] static Type list(Type element) {
    return Type{Kind::List, std::make_shared<const Type>(std::move(element))};
  }
  [[nodiscard]] bool is_numeric() const noexcept { return kind == Kind::Int || kind == Kind::Ratio || kind == Kind::Float; }
  [[nodiscard]] bool operator==(const Type& other) const;
};

// "int", "ratio", "[note]", ...
[[nodiscard]] std::string to_string(const Type& type);

struct Symbol {
  enum class Kind { Variable, Constant, Parameter, LoopVariable, Function, Pattern, Builtin };
  Kind kind = Kind::Variable;
  std::string name;
  Span span;                 // declaration (empty for builtins)
  Type type;                 // value type, or the return type of a callable
  std::vector<Type> params;  // callables only
};

struct SemanticInfo {
  std::vector<Symbol> symbols;
  // Type of every successfully analyzed expression, by Expr id.
  std::unordered_map<std::uint64_t, Type> expr_types;
  // NameExpr id (and the callee of a call) -> index into `symbols`.
  std::unordered_map<std::uint64_t, std::size_t> bindings;
};

struct SemanticResult {
  SemanticInfo info;
  std::vector<Diagnostic> diagnostics;  // in the order found (source order within a scope)

  [[nodiscard]] bool has_errors() const noexcept;
};

// `program` should come from lvce::lang::parse(); a tree containing syntax errors is analyzed on
// a best-effort basis (error nodes are skipped quietly).
[[nodiscard]] SemanticResult analyze(const Program& program);

}  // namespace lvce::lang
