#pragma once
// Abstract syntax tree (spec 10.3). Every node has a NodeId (unique within one parse) and a Span.
//
// Node ids are deterministic for a given text but are NOT stable across edits: inserting a
// statement shifts the ids after it. Long-term identity of generated events comes from explicit
// `@id("name")` annotations (spec 5.2); automatic reconciliation across edits is future work.
#include <cstdint>
#include <memory>
#include <string>
#include <variant>
#include <vector>

#include <lvce/core/model.hpp>
#include <lvce/lang/source.hpp>
#include <lvce/lang/token.hpp>

namespace lvce::lang {

using NodeId = core::SyntaxNodeId;

struct Expr;
struct Stmt;
struct TypeExpr;
using ExprPtr = std::unique_ptr<Expr>;
using StmtPtr = std::unique_ptr<Stmt>;
using TypePtr = std::unique_ptr<TypeExpr>;

// `int`, `a::b`, or a list type `[T]` (element != nullptr).
struct TypeExpr {
  NodeId id;
  Span span;
  std::vector<std::string> path;
  TypePtr element;
};

// -- expressions -----------------------------------------------------------------------------

struct IntLit { std::int64_t value = 0; };
struct FloatLit { double value = 0; };
struct StringLit { std::string value; };
struct NoteLit { int midi = 0; };
struct BoolLit { bool value = false; };
struct NameExpr { std::vector<std::string> path; };  // `x` or `a::b`
struct ListLit { std::vector<ExprPtr> elements; };
struct UnaryExpr { TokenKind op = TokenKind::Minus; ExprPtr operand; };  // - !
struct BinaryExpr { TokenKind op = TokenKind::Plus; ExprPtr lhs, rhs; };
struct RangeExpr { bool inclusive = false; ExprPtr lo, hi; };            // a..b, a..=b
struct CallExpr { ExprPtr callee; std::vector<ExprPtr> args; };
struct IndexExpr { ExprPtr base, index; };
struct FieldExpr { ExprPtr base; std::string name; };
struct ErrorExpr {};  // a syntax error was reported here

using ExprNode = std::variant<IntLit, FloatLit, StringLit, NoteLit, BoolLit, NameExpr, ListLit, UnaryExpr,
                              BinaryExpr, RangeExpr, CallExpr, IndexExpr, FieldExpr, ErrorExpr>;

struct Expr {
  NodeId id;
  Span span;
  ExprNode node;
};

// -- statements and declarations -------------------------------------------------------------

struct Annotation {  // @name or @name(args...)
  NodeId id;
  Span span;
  std::string name;
  std::vector<ExprPtr> args;
};

struct Block {
  NodeId id;
  Span span;  // from '{' to '}'
  std::vector<StmtPtr> stmts;
};

struct Param {
  NodeId id;
  Span span;
  std::string name;
  TypePtr type;  // optional
};

struct LetStmt { bool is_const = false; std::string name; Span name_span; TypePtr type; ExprPtr init; };
struct AssignStmt { TokenKind op = TokenKind::Eq; ExprPtr target, value; };  // = += -= *= /= %=
struct ExprStmt { ExprPtr expr; };
struct NoteStmt { ExprPtr pitch, duration, lyric; };  // lyric may be null
struct RestStmt { ExprPtr duration; };
struct BlockStmt { Block block; };
struct IfStmt { ExprPtr cond; Block then_block; StmtPtr else_branch; };  // else: BlockStmt or IfStmt
struct ForStmt { std::string var; Span var_span; ExprPtr iterable; Block body; };
struct WhileStmt { ExprPtr cond; Block body; };
struct ReturnStmt { ExprPtr value; };
struct BreakStmt {};
struct ContinueStmt {};
struct TempoStmt { ExprPtr value; };
struct MeterStmt { ExprPtr value; };
struct ContainerDecl {
  enum class Kind { Track, Part, Section };
  Kind kind = Kind::Track;
  std::string name;
  Span name_span;
  Block body;
};
struct FnDecl {  // `fn` (returns a value) or `pattern` (emits musical events)
  bool is_pattern = false;
  std::string name;
  Span name_span;
  std::vector<Param> params;
  TypePtr return_type;
  Block body;
};
struct EmptyStmt {};  // a stray ';'
struct ErrorStmt {};  // a syntax error was reported; the span covers the skipped text

using StmtNode = std::variant<LetStmt, AssignStmt, ExprStmt, NoteStmt, RestStmt, BlockStmt, IfStmt, ForStmt,
                              WhileStmt, ReturnStmt, BreakStmt, ContinueStmt, TempoStmt, MeterStmt,
                              ContainerDecl, FnDecl, EmptyStmt, ErrorStmt>;

struct Stmt {
  NodeId id;
  Span span;  // includes leading annotations
  std::vector<Annotation> annotations;
  StmtNode node;
};

struct Program {
  std::vector<StmtPtr> stmts;
};

// Compact S-expression rendering of the tree, for tests and debugging.
[[nodiscard]] std::string dump(const Program& program);
[[nodiscard]] std::string dump(const Expr& expr);

}  // namespace lvce::lang
