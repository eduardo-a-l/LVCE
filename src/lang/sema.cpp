#include <lvce/lang/sema.hpp>

#include <algorithm>
#include <cmath>
#include <set>

#include "const_fold.hpp"
#include <lvce/core/model.hpp>

namespace lvce::lang {

bool Type::operator==(const Type& other) const {
  if (kind != other.kind) return false;
  if (kind != Kind::List) return true;
  if (!element || !other.element) return element == other.element;
  return *element == *other.element;
}

std::string to_string(const Type& t) {
  switch (t.kind) {
    case Type::Kind::Unknown: return "<unknown>";
    case Type::Kind::Unit: return "unit";
    case Type::Kind::Bool: return "bool";
    case Type::Kind::Int: return "int";
    case Type::Kind::Ratio: return "ratio";
    case Type::Kind::Float: return "float";
    case Type::Kind::String: return "string";
    case Type::Kind::Note: return "note";
    case Type::Kind::Range: return "range";
    case Type::Kind::List: return "[" + (t.element ? to_string(*t.element) : std::string("<unknown>")) + "]";
  }
  return "?";
}

bool SemanticResult::has_errors() const noexcept {
  for (const auto& d : diagnostics) {
    if (d.severity == Severity::Error) return true;
  }
  return false;
}

namespace {

using detail::ConstValue;
using detail::PitchValue;
using detail::Rational;
using K = TokenKind;
using TK = Type::Kind;

const Type kUnknown = Type::of(TK::Unknown);
const Type kUnit = Type::of(TK::Unit);
const Type kBool = Type::of(TK::Bool);
const Type kInt = Type::of(TK::Int);
const Type kRatio = Type::of(TK::Ratio);
const Type kFloat = Type::of(TK::Float);
const Type kString = Type::of(TK::String);
const Type kNote = Type::of(TK::Note);
const Type kRange = Type::of(TK::Range);

bool unknown(const Type& t) { return t.kind == TK::Unknown; }

int rank(const Type& t) {
  switch (t.kind) {
    case TK::Int: return 0;
    case TK::Ratio: return 1;
    default: return 2;  // Float
  }
}
const Type& promote(const Type& a, const Type& b) { return rank(a) >= rank(b) ? a : b; }

// Implicit conversions: int -> ratio -> float, and an unknown type converts to/from anything.
bool assignable(const Type& from, const Type& to) {
  if (unknown(from) || unknown(to) || from == to) return true;
  if (from.is_numeric() && to.is_numeric()) return rank(from) < rank(to);
  if (from.kind == TK::List && to.kind == TK::List) {
    return !from.element || unknown(*from.element) || (to.element && *from.element == *to.element);
  }
  return false;
}

std::size_t edit_distance(const std::string& a, const std::string& b) {
  std::vector<std::size_t> prev(b.size() + 1), cur(b.size() + 1);
  for (std::size_t j = 0; j <= b.size(); ++j) prev[j] = j;
  for (std::size_t i = 1; i <= a.size(); ++i) {
    cur[0] = i;
    for (std::size_t j = 1; j <= b.size(); ++j) {
      cur[j] = std::min({prev[j] + 1, cur[j - 1] + 1, prev[j - 1] + (a[i - 1] == b[j - 1] ? 0 : 1)});
    }
    std::swap(prev, cur);
  }
  return prev[b.size()];
}

K base_op(K compound) {
  switch (compound) {
    case K::PlusEq: return K::Plus;
    case K::MinusEq: return K::Minus;
    case K::StarEq: return K::Star;
    case K::SlashEq: return K::Slash;
    default: return K::Percent;  // PercentEq
  }
}

enum class Where { Top, Track, Section, Part, Function, Pattern };

struct Ctx {
  Where where = Where::Top;
  bool in_loop = false;
  bool nested = false;  // inside a block ({...}, if, loop) of the enclosing construct
  Type ret = kUnit;
  bool is_pattern = false;
  bool has_declared_ret = false;
};

bool events_allowed(const Ctx& c) { return c.where == Where::Part || c.where == Where::Pattern; }

bool is_terminator(const Stmt& s) {
  return std::holds_alternative<ReturnStmt>(s.node) || std::holds_alternative<BreakStmt>(s.node) ||
         std::holds_alternative<ContinueStmt>(s.node);
}

bool always_returns(const std::vector<StmtPtr>& stmts);
bool stmt_always_returns(const Stmt& s) {
  if (std::holds_alternative<ReturnStmt>(s.node)) return true;
  if (const auto* b = std::get_if<BlockStmt>(&s.node)) return always_returns(b->block.stmts);
  if (const auto* i = std::get_if<IfStmt>(&s.node)) {
    return i->else_branch && always_returns(i->then_block.stmts) && stmt_always_returns(*i->else_branch);
  }
  return false;
}
bool always_returns(const std::vector<StmtPtr>& stmts) {
  for (const auto& s : stmts) {
    if (stmt_always_returns(*s)) return true;
  }
  return false;
}

class Analyzer {
 public:
  explicit Analyzer(const Program& program) : program_(program) {}

  SemanticResult run() {
    push_scope();  // builtins
    declare_builtin("voice", {kString}, kUnit);
    declare_builtin("len", {}, kInt);  // generic: checked by hand
    push_scope();  // program
    analyze_stmts(program_.stmts, Ctx{});
    return std::move(res_);
  }

 private:
  const Program& program_;
  SemanticResult res_;
  std::vector<std::unordered_map<std::string, std::size_t>> scopes_;
  std::unordered_map<std::uint64_t, ConstValue> consts_;       // Expr id -> folded value
  std::unordered_map<std::size_t, ConstValue> symbol_consts_;  // symbol -> value of a constant
  std::unordered_map<const FnDecl*, std::size_t> fn_symbols_;
  std::set<std::string> ids_seen_;

  // -- diagnostics ----------------------------------------------------------------------------

  void error(std::string code, std::string message, Span span) {
    res_.diagnostics.push_back(Diagnostic{Severity::Error, std::move(code), std::move(message), span});
  }
  void warn(std::string code, std::string message, Span span) {
    res_.diagnostics.push_back(Diagnostic{Severity::Warning, std::move(code), std::move(message), span});
  }
  void mismatch(Span span, const std::string& expected, const Type& found) {
    if (unknown(found)) return;
    error("sema.type-mismatch", "expected " + expected + ", found " + to_string(found), span);
  }

  // -- scopes ---------------------------------------------------------------------------------

  void push_scope() { scopes_.emplace_back(); }
  void pop_scope() { scopes_.pop_back(); }

  std::size_t add_symbol(Symbol s) {
    res_.info.symbols.push_back(std::move(s));
    return res_.info.symbols.size() - 1;
  }

  void declare_builtin(const std::string& name, std::vector<Type> params, Type ret) {
    Symbol s;
    s.kind = Symbol::Kind::Builtin;
    s.name = name;
    s.type = std::move(ret);
    s.params = std::move(params);
    scopes_.back()[name] = add_symbol(std::move(s));
  }

  // Returns the symbol index, or nullopt if the name already exists in the current scope.
  std::optional<std::size_t> declare(Symbol s) {
    auto& scope = scopes_.back();
    if (scope.count(s.name)) {
      error("sema.redeclared", "'" + s.name + "' is already declared in this scope", s.span);
      return std::nullopt;
    }
    const std::string name = s.name;
    const std::size_t idx = add_symbol(std::move(s));
    scope[name] = idx;
    return idx;
  }

  std::optional<std::size_t> lookup(const std::string& name) const {
    for (auto it = scopes_.rbegin(); it != scopes_.rend(); ++it) {
      const auto found = it->find(name);
      if (found != it->end()) return found->second;
    }
    return std::nullopt;
  }

  void undefined(const std::string& name, Span span) {
    std::string best;
    std::size_t best_d = 3;  // suggest only close matches (distance <= 2)
    for (const auto& scope : scopes_) {
      for (const auto& [n, idx] : scope) {
        (void)idx;
        const std::size_t d = edit_distance(name, n);
        if (d < best_d || (d == best_d && !best.empty() && n < best)) {
          best_d = d;
          best = n;
        }
      }
    }
    std::string msg = "undefined name '" + name + "'";
    if (!best.empty() && best_d <= 2 && best_d < name.size()) msg += " (did you mean '" + best + "'?)";
    error("sema.undefined-name", std::move(msg), span);
  }

  // -- types ----------------------------------------------------------------------------------

  Type resolve_type(const TypeExpr& t) {
    if (t.element) return Type::list(resolve_type(*t.element));
    if (t.path.size() == 1) {
      const std::string& n = t.path[0];
      if (n == "int") return kInt;
      if (n == "float") return kFloat;
      if (n == "ratio") return kRatio;
      if (n == "bool") return kBool;
      if (n == "string") return kString;
      if (n == "note") return kNote;
    }
    if (!t.path.empty()) {
      std::string full;
      for (const auto& p : t.path) full += (full.empty() ? "" : "::") + p;
      error("sema.unknown-type", "unknown type '" + full + "' (types: int, float, ratio, bool, string, note, [T])", t.span);
    }
    return kUnknown;
  }

  // -- expressions ----------------------------------------------------------------------------

  Type record(const Expr& e, Type t) {
    res_.info.expr_types[e.id.value] = t;
    return t;
  }

  const ConstValue* known(const Expr& e) const {
    const auto it = consts_.find(e.id.value);
    return it == consts_.end() ? nullptr : &it->second;
  }
  void set_const(const Expr& e, std::optional<ConstValue> v) {
    if (v) consts_[e.id.value] = std::move(*v);
  }

  // Like infer(), but a value is required: calling a pattern (unit) here is an error.
  Type value(const Expr& e, const Type* expected = nullptr) {
    Type t = infer(e, expected);
    if (t.kind == TK::Unit) {
      error("sema.void-value", "this expression has no value", e.span);
      return record(e, kUnknown);
    }
    return t;
  }

  Type infer(const Expr& e, const Type* expected = nullptr) {
    return std::visit([&](const auto& n) -> Type { return infer_node(e, n, expected); }, e.node);
  }

  Type infer_node(const Expr& e, const IntLit& n, const Type*) {
    set_const(e, ConstValue{n.value});
    return record(e, kInt);
  }
  Type infer_node(const Expr& e, const FloatLit& n, const Type*) {
    set_const(e, ConstValue{n.value});
    return record(e, kFloat);
  }
  Type infer_node(const Expr& e, const StringLit& n, const Type*) {
    set_const(e, ConstValue{n.value});
    return record(e, kString);
  }
  Type infer_node(const Expr& e, const NoteLit& n, const Type*) {
    set_const(e, ConstValue{PitchValue{n.midi}});
    return record(e, kNote);
  }
  Type infer_node(const Expr& e, const BoolLit& n, const Type*) {
    set_const(e, ConstValue{n.value});
    return record(e, kBool);
  }
  Type infer_node(const Expr& e, const ErrorExpr&, const Type*) { return record(e, kUnknown); }

  Type infer_node(const Expr& e, const NameExpr& n, const Type*) {
    if (n.path.size() > 1) {
      error("sema.unknown-path", "qualified names are not supported yet (modules are planned)", e.span);
      return record(e, kUnknown);
    }
    const auto idx = lookup(n.path[0]);
    if (!idx) {
      undefined(n.path[0], e.span);
      return record(e, kUnknown);
    }
    res_.info.bindings[e.id.value] = *idx;
    const Symbol& s = res_.info.symbols[*idx];
    if (s.kind == Symbol::Kind::Function || s.kind == Symbol::Kind::Pattern || s.kind == Symbol::Kind::Builtin) {
      error("sema.function-as-value", "'" + s.name + "' is a function; call it as " + s.name + "(...)", e.span);
      return record(e, kUnknown);
    }
    if (const auto c = symbol_consts_.find(*idx); c != symbol_consts_.end()) consts_[e.id.value] = c->second;
    return record(e, s.type);
  }

  Type infer_node(const Expr& e, const ListLit& n, const Type* expected) {
    if (expected && expected->kind == TK::List && expected->element) {
      const Type& want = *expected->element;
      for (const auto& el : n.elements) {
        const Type t = value(*el, &want);
        if (!assignable(t, want)) mismatch(el->span, "list element of type " + to_string(want), t);
      }
      return record(e, *expected);
    }
    if (n.elements.empty()) {
      error("sema.cannot-infer-list-type", "cannot infer the element type of an empty list; add a type annotation", e.span);
      return record(e, Type::list(kUnknown));
    }
    Type elem = value(*n.elements[0]);
    for (std::size_t i = 1; i < n.elements.size(); ++i) {
      const Type t = value(*n.elements[i]);
      if (unknown(t)) continue;
      if (unknown(elem)) {
        elem = t;
      } else if (assignable(t, elem)) {
        // fits as is
      } else if (assignable(elem, t)) {
        elem = t;  // numeric widening: [1, 2.5] is [float]
      } else {
        error("sema.mixed-list", "list elements must share one type: found " + to_string(elem) + " and " + to_string(t),
              n.elements[i]->span);
      }
    }
    return record(e, Type::list(elem));
  }

  Type infer_node(const Expr& e, const UnaryExpr& n, const Type*) {
    const Type t = value(*n.operand);
    Type result = kUnknown;
    if (unknown(t)) {
      result = n.op == K::Bang ? kBool : kUnknown;
    } else if (n.op == K::Bang) {
      if (t.kind == TK::Bool) result = kBool;
      else mismatch(n.operand->span, "bool", t);
    } else if (t.is_numeric()) {
      result = t;
    } else {
      mismatch(n.operand->span, "a number", t);
    }
    if (const auto* v = known(*n.operand)) set_const(e, detail::fold_unary(n.op, *v));
    return record(e, result);
  }

  Type binary_type(K op, const Type& l, const Type& r, const Expr& e) {
    const bool cmp = op == K::Lt || op == K::LtEq || op == K::Gt || op == K::GtEq || op == K::EqEq || op == K::BangEq ||
                     op == K::AmpAmp || op == K::PipePipe;
    if (unknown(l) || unknown(r)) return cmp ? kBool : kUnknown;
    auto bad = [&]() {
      std::string sym(to_string(op));
      sym = sym.substr(1, sym.size() - 2);
      error("sema.invalid-operands", "operator '" + sym + "' cannot be applied to " + to_string(l) + " and " + to_string(r),
            e.span);
      return cmp ? kBool : kUnknown;
    };
    const bool nums = l.is_numeric() && r.is_numeric();
    switch (op) {
      case K::Plus:
        if (l.kind == TK::String && r.kind == TK::String) return kString;
        if ((l.kind == TK::Note && r.kind == TK::Int) || (l.kind == TK::Int && r.kind == TK::Note)) return kNote;
        return nums ? promote(l, r) : bad();
      case K::Minus:
        if (l.kind == TK::Note && r.kind == TK::Int) return kNote;
        if (l.kind == TK::Note && r.kind == TK::Note) return kInt;  // distance in semitones
        return nums ? promote(l, r) : bad();
      case K::Star:
        return nums ? promote(l, r) : bad();
      case K::Slash:
        if (!nums) return bad();
        return (l.kind == TK::Float || r.kind == TK::Float) ? kFloat : kRatio;  // exact: 1/4 is a ratio
      case K::Percent:
        if (l.kind == TK::Int && r.kind == TK::Int) return kInt;
        if (nums && l.kind != TK::Ratio && r.kind != TK::Ratio) return kFloat;
        return bad();
      case K::StarStar:
        if (l.kind == TK::Int && r.kind == TK::Int) return kInt;
        if (l.kind == TK::Ratio && r.kind == TK::Int) return kRatio;
        if (nums && (l.kind == TK::Float || r.kind == TK::Float)) return kFloat;
        return bad();
      case K::Lt: case K::LtEq: case K::Gt: case K::GtEq:
        if (nums || (l.kind == TK::Note && r.kind == TK::Note) || (l.kind == TK::String && r.kind == TK::String)) return kBool;
        return bad();
      case K::EqEq: case K::BangEq:
        return (nums || l == r) ? kBool : bad();
      case K::AmpAmp: case K::PipePipe:
        return (l.kind == TK::Bool && r.kind == TK::Bool) ? kBool : bad();
      default:
        return bad();
    }
  }

  Type infer_node(const Expr& e, const BinaryExpr& n, const Type*) {
    const Type l = value(*n.lhs);
    const Type r = value(*n.rhs);
    const Type result = binary_type(n.op, l, r, e);
    const ConstValue* a = known(*n.lhs);
    const ConstValue* b = known(*n.rhs);
    if (b && (n.op == K::Slash || n.op == K::Percent)) {
      const auto rb = detail::as_ratio(*b);
      const auto db = detail::as_double(*b);
      if ((rb && rb->num == 0) || (!rb && db && *db == 0.0)) {
        error("sema.division-by-zero", "division by zero", n.rhs->span);
        return record(e, result);
      }
    }
    if (n.op == K::StarStar && l.kind == TK::Int && r.kind == TK::Int && b) {
      if (const auto* ib = std::get_if<std::int64_t>(b); ib && *ib < 0) {
        error("sema.negative-exponent", "an int raised to a negative power is not an int; use a ratio or float base", n.rhs->span);
        return record(e, result);
      }
    }
    if (a && b && !unknown(result)) set_const(e, detail::fold_binary(n.op, *a, *b));
    return record(e, result);
  }

  Type infer_node(const Expr& e, const RangeExpr& n, const Type*) {
    const Type lo = value(*n.lo);
    const Type hi = value(*n.hi);
    if (!unknown(lo) && lo.kind != TK::Int) mismatch(n.lo->span, "int", lo);
    if (!unknown(hi) && hi.kind != TK::Int) mismatch(n.hi->span, "int", hi);
    return record(e, kRange);
  }

  Type infer_node(const Expr& e, const IndexExpr& n, const Type*) {
    const Type base = value(*n.base);
    const Type idx = value(*n.index);
    if (!unknown(idx) && idx.kind != TK::Int) mismatch(n.index->span, "int", idx);
    if (unknown(base)) return record(e, kUnknown);
    if (base.kind != TK::List) {
      error("sema.not-indexable", "a value of type " + to_string(base) + " cannot be indexed", n.base->span);
      return record(e, kUnknown);
    }
    return record(e, base.element ? *base.element : kUnknown);
  }

  Type infer_node(const Expr& e, const FieldExpr& n, const Type*) {
    const Type base = value(*n.base);
    if (!unknown(base)) {
      error("sema.no-such-field", "a value of type " + to_string(base) + " has no field '" + n.name + "'", e.span);
    }
    return record(e, kUnknown);
  }

  Type infer_node(const Expr& e, const CallExpr& n, const Type*) {
    auto args_only = [&] {
      for (const auto& a : n.args) (void)value(*a);
    };
    const auto* callee = std::get_if<NameExpr>(&n.callee->node);
    if (!callee || callee->path.size() != 1) {
      if (callee) error("sema.unknown-path", "qualified names are not supported yet (modules are planned)", n.callee->span);
      else error("sema.not-callable", "only named functions can be called", n.callee->span);
      args_only();
      return record(e, kUnknown);
    }
    const auto idx = lookup(callee->path[0]);
    if (!idx) {
      undefined(callee->path[0], n.callee->span);
      args_only();
      return record(e, kUnknown);
    }
    res_.info.bindings[n.callee->id.value] = *idx;
    const Symbol sym = res_.info.symbols[*idx];  // copy: the table may grow while checking arguments
    const bool callable = sym.kind == Symbol::Kind::Function || sym.kind == Symbol::Kind::Pattern ||
                          sym.kind == Symbol::Kind::Builtin;
    if (!callable) {
      error("sema.not-callable", "'" + sym.name + "' is a " + to_string(sym.type) + ", not a function", n.callee->span);
      args_only();
      return record(e, kUnknown);
    }
    if (sym.kind == Symbol::Kind::Builtin && sym.name == "len") {
      if (n.args.size() != 1) {
        error("sema.wrong-arity", "'len' takes 1 argument, found " + std::to_string(n.args.size()), e.span);
        args_only();
        return record(e, kInt);
      }
      const Type t = value(*n.args[0]);
      if (!unknown(t) && t.kind != TK::List && t.kind != TK::String) mismatch(n.args[0]->span, "a list or string", t);
      return record(e, kInt);
    }
    if (n.args.size() != sym.params.size()) {
      error("sema.wrong-arity",
            "'" + sym.name + "' takes " + std::to_string(sym.params.size()) + " argument" + (sym.params.size() == 1 ? "" : "s") +
                ", found " + std::to_string(n.args.size()),
            e.span);
      args_only();
      return record(e, sym.type);
    }
    for (std::size_t i = 0; i < n.args.size(); ++i) {
      const Type t = value(*n.args[i], &sym.params[i]);
      if (!assignable(t, sym.params[i])) mismatch(n.args[i]->span, to_string(sym.params[i]), t);
    }
    return record(e, sym.type);
  }

  // -- constants ------------------------------------------------------------------------------

  bool is_constant(const Expr& e) const {
    return std::visit(
        [&](const auto& n) -> bool {
          using T = std::decay_t<decltype(n)>;
          if constexpr (std::is_same_v<T, IntLit> || std::is_same_v<T, FloatLit> || std::is_same_v<T, StringLit> ||
                        std::is_same_v<T, NoteLit> || std::is_same_v<T, BoolLit> || std::is_same_v<T, ErrorExpr>) {
            return true;
          } else if constexpr (std::is_same_v<T, NameExpr>) {
            const auto b = res_.info.bindings.find(e.id.value);
            return b == res_.info.bindings.end() || res_.info.symbols[b->second].kind == Symbol::Kind::Constant;
          } else if constexpr (std::is_same_v<T, ListLit>) {
            return std::all_of(n.elements.begin(), n.elements.end(), [&](const ExprPtr& x) { return is_constant(*x); });
          } else if constexpr (std::is_same_v<T, UnaryExpr>) {
            return is_constant(*n.operand);
          } else if constexpr (std::is_same_v<T, BinaryExpr>) {
            return is_constant(*n.lhs) && is_constant(*n.rhs);
          } else if constexpr (std::is_same_v<T, RangeExpr>) {
            return is_constant(*n.lo) && is_constant(*n.hi);
          } else {
            return false;  // calls, indexing, fields
          }
        },
        e.node);
  }

  // -- musical validation ---------------------------------------------------------------------

  void check_duration(const Expr& e, const Type& t) {
    if (!unknown(t) && t.kind != TK::Int && t.kind != TK::Ratio) {
      error("sema.type-mismatch",
            "expected a duration (int or ratio such as 1/4), found " + to_string(t) +
                (t.kind == TK::Float ? "; durations are exact fractions, not floats" : ""),
            e.span);
      return;
    }
    if (const auto* v = known(e)) {
      if (const auto r = detail::as_ratio(*v); r && r->num <= 0) {
        error("sema.invalid-duration", "a duration must be greater than zero", e.span);
      }
    }
  }

  void check_pitch(const Expr& e, const Type& t) {
    if (!unknown(t) && t.kind != TK::Note && t.kind != TK::Int) {
      mismatch(e.span, "a note (C4) or a MIDI number", t);
      return;
    }
    if (const auto* v = known(e)) {
      std::optional<std::int64_t> midi;
      if (const auto* p = std::get_if<PitchValue>(v)) midi = p->midi;
      else if (const auto* i = std::get_if<std::int64_t>(v)) midi = *i;
      if (midi && (*midi < 0 || *midi > 127)) {
        error("sema.pitch-out-of-range", "pitch " + std::to_string(*midi) + " is outside the MIDI range 0..127", e.span);
      }
    }
  }

  void check_meter(const Expr& e) {
    (void)value(e);
    const auto* b = std::get_if<BinaryExpr>(&e.node);
    const IntLit* num = b && b->op == K::Slash ? std::get_if<IntLit>(&b->lhs->node) : nullptr;
    const IntLit* den = b && b->op == K::Slash ? std::get_if<IntLit>(&b->rhs->node) : nullptr;
    if (!num || !den) {
      error("sema.invalid-meter", "a meter is written as numerator/denominator with integer literals, e.g. 4/4 or 6/8", e.span);
      return;
    }
    const auto d = den->value;
    const bool pow2 = d >= 1 && d <= 64 && (d & (d - 1)) == 0;
    if (num->value < 1 || num->value > 64 || !pow2) {
      error("sema.invalid-meter", "meter numerator must be 1..64 and denominator a power of two up to 64", e.span);
    }
  }

  void check_tempo(const Expr& e) {
    const Type t = value(e);
    if (!unknown(t) && !t.is_numeric()) {
      mismatch(e.span, "a number of beats per minute", t);
      return;
    }
    if (const auto* v = known(e)) {
      const auto d = detail::as_double(*v);
      if (d && (!(*d > 0.0) || *d > 1000.0)) {
        error("sema.invalid-tempo", "tempo must be greater than 0 and at most 1000 BPM", e.span);
      }
    }
  }

  // -- annotations ----------------------------------------------------------------------------

  void check_annotations(const Stmt& s) {
    bool has_vibrato = false;
    std::set<std::string> given;
    for (const auto& a : s.annotations) {
      if (a.name == "volume" || a.name == "velocity" || a.name == "flags" || a.name == "pan") {
        const bool sounding = std::holds_alternative<NoteStmt>(s.node) || std::holds_alternative<ForStmt>(s.node) ||
                              std::holds_alternative<WhileStmt>(s.node) || std::holds_alternative<ContainerDecl>(s.node) ||
                              std::holds_alternative<ExprStmt>(s.node);
        if (!sounding) error("sema.misplaced-annotation", "@" + a.name + " applies to notes, calls, loops and containers", a.span);
        if (!given.insert(a.name).second) error("sema.invalid-annotation", "@" + a.name + " is given twice", a.span);
        if (a.args.size() != 1) error("sema.invalid-annotation", "@" + a.name + " takes exactly one value", a.span);
        const bool text = a.name == "flags";
        for (const auto& arg : a.args) {
          const auto t = to_string(value(*arg));
          const bool fits = text ? t == "string" : (t == "int" || t == "float" || t == "ratio");
          if (!fits && t != "<error>") {
            error("sema.invalid-annotation", "@" + a.name + (text ? " takes a string, not " : " takes a number, not ") + t, arg->span);
          }
        }
        continue;
      }
      if (a.name == "vibrato") {
        const bool sounding = std::holds_alternative<NoteStmt>(s.node) || std::holds_alternative<ForStmt>(s.node) ||
                              std::holds_alternative<WhileStmt>(s.node) || std::holds_alternative<ContainerDecl>(s.node) ||
                              std::holds_alternative<ExprStmt>(s.node);
        if (!sounding) error("sema.misplaced-annotation", "@vibrato applies to notes, calls, loops and containers", a.span);
        if (has_vibrato) error("sema.invalid-annotation", "@vibrato is given twice", a.span);
        has_vibrato = true;
        if (a.args.size() > 3) error("sema.invalid-annotation", "@vibrato takes at most: depth in cents, rate in Hz, delay in seconds", a.span);
        for (const auto& arg : a.args) {
          const auto t = to_string(value(*arg));
          if (t != "int" && t != "float" && t != "ratio" && t != "<error>") {
            error("sema.invalid-annotation", "@vibrato takes numbers, not " + t, arg->span);
          }
        }
        continue;
      }
      if (a.name != "id") {
        warn("sema.unknown-annotation", "unknown annotation '@" + a.name + "' (known: @id, @vibrato, @volume, @pan, @velocity, @flags)", a.span);
        continue;
      }
      const bool targetable = std::holds_alternative<NoteStmt>(s.node) || std::holds_alternative<RestStmt>(s.node) ||
                              std::holds_alternative<ForStmt>(s.node) || std::holds_alternative<WhileStmt>(s.node) ||
                              std::holds_alternative<ContainerDecl>(s.node) || std::holds_alternative<ExprStmt>(s.node);
      if (!targetable) {
        error("sema.misplaced-annotation", "@id applies to notes, rests, calls, loops and containers", a.span);
        continue;
      }
      const StringLit* name = a.args.size() == 1 ? std::get_if<StringLit>(&a.args[0]->node) : nullptr;
      for (const auto& arg : a.args) (void)value(*arg);
      if (!name) {
        error("sema.invalid-annotation", "@id takes exactly one string literal, e.g. @id(\"verse1\")", a.span);
        continue;
      }
      if (const auto id = core::EventIdentity::named(name->value); !id) {
        error("sema.invalid-annotation", "invalid @id: " + id.error(), a.span);
        continue;
      }
      if (!ids_seen_.insert(name->value).second) {
        error("sema.duplicate-id", "the id \"" + name->value + "\" is used more than once", a.span);
      }
    }
  }

  // -- statements -----------------------------------------------------------------------------

  void analyze_block(const Block& b, const Ctx& ctx) {
    Ctx inner = ctx;
    inner.nested = true;
    push_scope();
    analyze_stmts(b.stmts, inner);
    pop_scope();
  }

  void hoist_functions(const std::vector<StmtPtr>& stmts) {
    for (const auto& s : stmts) {
      const auto* fn = std::get_if<FnDecl>(&s->node);
      if (!fn || fn->name.empty()) continue;
      Symbol sym;
      sym.kind = fn->is_pattern ? Symbol::Kind::Pattern : Symbol::Kind::Function;
      sym.name = fn->name;
      sym.span = fn->name_span;
      for (const auto& p : fn->params) {
        if (!p.type) {
          error("sema.missing-param-type", "parameter '" + p.name + "' needs a type annotation (type inference is not available yet)", p.span);
          sym.params.push_back(kUnknown);
        } else {
          sym.params.push_back(resolve_type(*p.type));
        }
      }
      if (fn->is_pattern) {
        if (fn->return_type) error("sema.pattern-return-type", "a pattern emits events and cannot have a return type", fn->return_type->span);
        sym.type = kUnit;
      } else {
        sym.type = fn->return_type ? resolve_type(*fn->return_type) : kUnit;
      }
      if (const auto idx = declare(std::move(sym))) fn_symbols_[fn] = *idx;
    }
  }

  void analyze_stmts(const std::vector<StmtPtr>& stmts, const Ctx& ctx) {
    if (ctx.where == Where::Top && !ctx.nested) hoist_functions(stmts);
    std::set<std::string> container_names;
    bool unreachable_reported = false;
    bool terminated = false;
    for (const auto& s : stmts) {
      if (terminated && !unreachable_reported && !std::holds_alternative<EmptyStmt>(s->node) &&
          !std::holds_alternative<ErrorStmt>(s->node)) {
        warn("sema.unreachable-code", "this code can never run", s->span);
        unreachable_reported = true;
      }
      if (const auto* c = std::get_if<ContainerDecl>(&s->node); c && !c->name.empty()) {
        if (!container_names.insert(c->name).second) {
          error("sema.duplicate-name", "'" + c->name + "' is already used by another track, section or part here", c->name_span);
        }
      }
      analyze_stmt(*s, ctx);
      if (is_terminator(*s) || stmt_always_returns(*s)) terminated = true;
    }
  }

  void analyze_stmt(const Stmt& s, const Ctx& ctx) {
    check_annotations(s);
    std::visit([&](const auto& n) { analyze_node(s, n, ctx); }, s.node);
  }

  void analyze_node(const Stmt&, const EmptyStmt&, const Ctx&) {}
  void analyze_node(const Stmt&, const ErrorStmt&, const Ctx&) {}

  void analyze_node(const Stmt& s, const LetStmt& n, const Ctx&) {
    Type declared = kUnknown;
    const bool has_type = n.type != nullptr;
    if (has_type) declared = resolve_type(*n.type);
    Type t = declared;
    if (n.init) {
      const Type init = value(*n.init, has_type ? &declared : nullptr);
      if (has_type) {
        if (!assignable(init, declared)) mismatch(n.init->span, to_string(declared), init);
      } else {
        t = init;
      }
      if (n.is_const && !is_constant(*n.init)) {
        error("sema.const-not-constant", "the value of a constant must be built from literals, other constants and operators", n.init->span);
      }
    }
    if (n.name.empty()) return;
    Symbol sym;
    sym.kind = n.is_const ? Symbol::Kind::Constant : Symbol::Kind::Variable;
    sym.name = n.name;
    sym.span = n.name_span;
    sym.type = t;
    const auto idx = declare(std::move(sym));
    if (idx && n.is_const && n.init) {
      if (const auto* v = known(*n.init)) symbol_consts_[*idx] = *v;
    }
    (void)s;
  }

  const NameExpr* root_name(const Expr& e) const {
    if (const auto* n = std::get_if<NameExpr>(&e.node)) return n;
    if (const auto* i = std::get_if<IndexExpr>(&e.node)) return root_name(*i->base);
    if (const auto* f = std::get_if<FieldExpr>(&e.node)) return root_name(*f->base);
    return nullptr;
  }
  const Expr& root_expr(const Expr& e) const {
    if (const auto* i = std::get_if<IndexExpr>(&e.node)) return root_expr(*i->base);
    if (const auto* f = std::get_if<FieldExpr>(&e.node)) return root_expr(*f->base);
    return e;
  }

  void analyze_node(const Stmt&, const AssignStmt& n, const Ctx&) {
    const Type target = value(*n.target);
    if (const NameExpr* root = root_name(*n.target)) {
      (void)root;
      const Expr& re = root_expr(*n.target);
      if (const auto b = res_.info.bindings.find(re.id.value); b != res_.info.bindings.end()) {
        const Symbol& sym = res_.info.symbols[b->second];
        if (sym.kind != Symbol::Kind::Variable) {
          const char* what = sym.kind == Symbol::Kind::Constant ? "constant" : sym.kind == Symbol::Kind::Parameter ? "parameter" : "loop variable";
          error("sema.assign-to-immutable", std::string("cannot assign to ") + what + " '" + sym.name + "'", n.target->span);
        }
      }
    }
    const Type v = value(*n.value, n.op == K::Eq ? &target : nullptr);
    if (n.op == K::Eq) {
      if (!assignable(v, target)) mismatch(n.value->span, to_string(target), v);
    } else {
      const Type result = binary_type(base_op(n.op), target, v, *n.target);
      if (!unknown(result) && !assignable(result, target)) mismatch(n.value->span, to_string(target), result);
    }
  }

  void analyze_node(const Stmt&, const ExprStmt& n, const Ctx& ctx) {
    if (!n.expr) return;
    const Type t = infer(*n.expr);
    const auto* call = std::get_if<CallExpr>(&n.expr->node);
    if (!call) {
      if (!std::holds_alternative<ErrorExpr>(n.expr->node)) warn("sema.unused-expression", "this expression has no effect", n.expr->span);
      return;
    }
    (void)t;
    if (const auto b = res_.info.bindings.find(call->callee->id.value); b != res_.info.bindings.end()) {
      const Symbol& sym = res_.info.symbols[b->second];
      if (sym.kind == Symbol::Kind::Pattern && !events_allowed(ctx)) {
        error("sema.misplaced-event", "pattern '" + sym.name + "' emits events, so it can only be called inside a part or another pattern", n.expr->span);
      }
    }
  }

  void analyze_node(const Stmt& s, const NoteStmt& n, const Ctx& ctx) {
    if (!events_allowed(ctx)) error("sema.misplaced-event", "a note can only appear inside a part or a pattern", s.span);
    if (n.pitch) check_pitch(*n.pitch, value(*n.pitch));
    if (n.duration) check_duration(*n.duration, value(*n.duration));
    if (n.lyric) {
      const Type t = value(*n.lyric);
      if (!unknown(t) && t.kind != TK::String) mismatch(n.lyric->span, "a lyric string", t);
    }
  }

  void analyze_node(const Stmt& s, const RestStmt& n, const Ctx& ctx) {
    if (!events_allowed(ctx)) error("sema.misplaced-event", "a rest can only appear inside a part or a pattern", s.span);
    if (n.duration) check_duration(*n.duration, value(*n.duration));
  }

  void analyze_node(const Stmt& s, const TempoStmt& n, const Ctx& ctx) {
    if (ctx.where == Where::Function || ctx.where == Where::Pattern) {
      error("sema.misplaced-tempo", "tempo cannot be changed inside a function or pattern", s.span);
    }
    if (n.value) check_tempo(*n.value);
  }

  void analyze_node(const Stmt& s, const MeterStmt& n, const Ctx& ctx) {
    if (ctx.where == Where::Function || ctx.where == Where::Pattern) {
      error("sema.misplaced-meter", "meter cannot be changed inside a function or pattern", s.span);
    }
    if (n.value) check_meter(*n.value);
  }

  void analyze_node(const Stmt&, const BlockStmt& n, const Ctx& ctx) { analyze_block(n.block, ctx); }

  void condition(const Expr* e) {
    if (!e) return;
    const Type t = value(*e);
    if (!unknown(t) && t.kind != TK::Bool) mismatch(e->span, "a bool condition", t);
  }

  void analyze_node(const Stmt&, const IfStmt& n, const Ctx& ctx) {
    condition(n.cond.get());
    analyze_block(n.then_block, ctx);
    if (n.else_branch) analyze_stmt(*n.else_branch, ctx);
  }

  void analyze_node(const Stmt&, const WhileStmt& n, const Ctx& ctx) {
    condition(n.cond.get());
    Ctx inner = ctx;
    inner.in_loop = true;
    analyze_block(n.body, inner);
  }

  void analyze_node(const Stmt&, const ForStmt& n, const Ctx& ctx) {
    Type elem = kUnknown;
    if (n.iterable) {
      const Type it = value(*n.iterable);
      if (it.kind == TK::Range) elem = kInt;
      else if (it.kind == TK::List && it.element) elem = *it.element;
      else if (!unknown(it)) error("sema.not-iterable", "cannot loop over a value of type " + to_string(it) + " (use a range like 0..4 or a list)", n.iterable->span);
    }
    push_scope();
    if (!n.var.empty()) {
      Symbol v;
      v.kind = Symbol::Kind::LoopVariable;
      v.name = n.var;
      v.span = n.var_span;
      v.type = elem;
      declare(std::move(v));
    }
    Ctx inner = ctx;
    inner.in_loop = true;
    analyze_block(n.body, inner);
    pop_scope();
  }

  void analyze_node(const Stmt& s, const ReturnStmt& n, const Ctx& ctx) {
    if (ctx.where != Where::Function && ctx.where != Where::Pattern) {
      error("sema.misplaced-return", "'return' is only allowed inside a function or pattern", s.span);
      if (n.value) (void)value(*n.value);
      return;
    }
    if (!n.value) {
      if (!ctx.is_pattern && ctx.ret.kind != TK::Unit && !unknown(ctx.ret)) {
        error("sema.missing-return-value", "this function must return a " + to_string(ctx.ret), s.span);
      }
      return;
    }
    const Type t = value(*n.value, ctx.is_pattern || !ctx.has_declared_ret ? nullptr : &ctx.ret);
    if (ctx.is_pattern) {
      error("sema.return-value-in-pattern", "a pattern cannot return a value", n.value->span);
    } else if (!ctx.has_declared_ret) {
      error("sema.return-without-type", "this function has no return type; add '-> " + (unknown(t) ? std::string("type") : to_string(t)) + "' to return a value", n.value->span);
    } else if (!assignable(t, ctx.ret)) {
      mismatch(n.value->span, to_string(ctx.ret), t);
    }
  }

  void analyze_node(const Stmt& s, const BreakStmt&, const Ctx& ctx) {
    if (!ctx.in_loop) error("sema.misplaced-break", "'break' is only allowed inside a loop", s.span);
  }
  void analyze_node(const Stmt& s, const ContinueStmt&, const Ctx& ctx) {
    if (!ctx.in_loop) error("sema.misplaced-continue", "'continue' is only allowed inside a loop", s.span);
  }

  void analyze_node(const Stmt& s, const ContainerDecl& n, const Ctx& ctx) {
    using Kind = ContainerDecl::Kind;
    bool ok = true;
    Where inner = Where::Track;
    const char* name = "track";
    switch (n.kind) {
      case Kind::Track: ok = ctx.where == Where::Top; inner = Where::Track; name = "track"; break;
      case Kind::Section: ok = ctx.where == Where::Track || ctx.where == Where::Section; inner = Where::Section; name = "section"; break;
      case Kind::Part: ok = ctx.where == Where::Track || ctx.where == Where::Section; inner = Where::Part; name = "part"; break;
    }
    if (!ok) {
      const char* need = n.kind == Kind::Track ? "at the top level of a file" : "inside a track or section";
      error("sema.misplaced-container", std::string("a ") + name + " can only appear " + need, s.span);
    }
    Ctx c;
    c.where = inner;
    push_scope();
    analyze_stmts(n.body.stmts, c);
    pop_scope();
  }

  void analyze_node(const Stmt& s, const FnDecl& n, const Ctx& ctx) {
    if (ctx.where != Where::Top || ctx.nested) {
      error("sema.misplaced-declaration", std::string(n.is_pattern ? "patterns" : "functions") + " can only be declared at the top level", s.span);
      return;
    }
    const auto it = fn_symbols_.find(&n);
    if (it == fn_symbols_.end()) return;  // duplicate or unnamed: already reported
    const Symbol sym = res_.info.symbols[it->second];
    Ctx c;
    c.where = n.is_pattern ? Where::Pattern : Where::Function;
    c.is_pattern = n.is_pattern;
    c.ret = sym.type;
    c.has_declared_ret = !n.is_pattern && n.return_type != nullptr;
    push_scope();
    for (std::size_t i = 0; i < n.params.size(); ++i) {
      Symbol p;
      p.kind = Symbol::Kind::Parameter;
      p.name = n.params[i].name;
      p.span = n.params[i].span;
      p.type = i < sym.params.size() ? sym.params[i] : kUnknown;
      if (!p.name.empty()) declare(std::move(p));
    }
    analyze_stmts(n.body.stmts, c);  // params and the body's top level share one scope
    pop_scope();
    if (!n.is_pattern && c.has_declared_ret && !unknown(sym.type) && sym.type.kind != TK::Unit && !always_returns(n.body.stmts)) {
      error("sema.missing-return", "not every path of '" + n.name + "' returns a value", n.name_span);
    }
  }
};

}  // namespace

SemanticResult analyze(const Program& program) { return Analyzer(program).run(); }

}  // namespace lvce::lang
