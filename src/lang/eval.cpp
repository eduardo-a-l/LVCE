#include <lvce/lang/eval.hpp>

#include <algorithm>
#include <limits>
#include <memory>
#include <unordered_map>
#include <variant>

#include "const_fold.hpp"

namespace lvce::lang {
namespace {

using detail::ConstValue;
using detail::PitchValue;
using detail::Rational;
using K = TokenKind;
using TK = Type::Kind;

constexpr std::int64_t kTicksPerWhole = 4 * core::kTicksPerQuarter;  // 1920
constexpr std::int64_t kMaxTicks = std::int64_t{1} << 50;            // far beyond any real piece
constexpr std::uint32_t kCallMarker = 0xFFFFFFFFU;                   // see call_path_entry()

// -- runtime values ---------------------------------------------------------------------------

struct Value;
using ListPtr = std::shared_ptr<std::vector<Value>>;
struct RangeValue {
  std::int64_t lo = 0;
  std::int64_t hi = 0;
  bool inclusive = false;
};
struct Value {
  using Var = std::variant<std::monostate, std::int64_t, Rational, double, bool, std::string, PitchValue, ListPtr, RangeValue>;
  Var v;  // monostate = unit (also the "poison" left behind by a failed declaration)
};

template <class T>
Value mk(T x) {
  return Value{Value::Var(std::in_place_type<T>, std::move(x))};
}

bool is_unit(const Value& v) { return std::holds_alternative<std::monostate>(v.v); }

std::optional<ConstValue> to_const(const Value& v) {
  if (const auto* i = std::get_if<std::int64_t>(&v.v)) return ConstValue{*i};
  if (const auto* r = std::get_if<Rational>(&v.v)) return ConstValue{*r};
  if (const auto* d = std::get_if<double>(&v.v)) return ConstValue{*d};
  if (const auto* b = std::get_if<bool>(&v.v)) return ConstValue{*b};
  if (const auto* s = std::get_if<std::string>(&v.v)) return ConstValue{*s};
  if (const auto* p = std::get_if<PitchValue>(&v.v)) return ConstValue{*p};
  return std::nullopt;
}

Value from_const(const ConstValue& c) {
  if (const auto* i = std::get_if<std::int64_t>(&c)) return mk<std::int64_t>(*i);
  if (const auto* r = std::get_if<Rational>(&c)) return mk<Rational>(*r);
  if (const auto* d = std::get_if<double>(&c)) return mk<double>(*d);
  if (const auto* b = std::get_if<bool>(&c)) return mk<bool>(*b);
  if (const auto* s = std::get_if<std::string>(&c)) return mk<std::string>(*s);
  return mk<PitchValue>(std::get<PitchValue>(c));
}

bool is_number(const Value& v) {
  return std::holds_alternative<std::int64_t>(v.v) || std::holds_alternative<Rational>(v.v) ||
         std::holds_alternative<double>(v.v);
}

// Implicit conversions of the type system (int -> ratio -> float), applied wherever a value
// crosses a typed boundary so later arithmetic follows the static types.
Value coerce(Value v, const Type& to) {
  switch (to.kind) {
    case TK::Ratio:
      if (const auto* i = std::get_if<std::int64_t>(&v.v)) return mk<Rational>(Rational{*i, 1});
      break;
    case TK::Float:
      if (const auto* i = std::get_if<std::int64_t>(&v.v)) return mk<double>(static_cast<double>(*i));
      if (const auto* r = std::get_if<Rational>(&v.v)) {
        return mk<double>(static_cast<double>(r->num) / static_cast<double>(r->den));
      }
      break;
    case TK::List:
      if (auto* lp = std::get_if<ListPtr>(&v.v); lp && to.element) {
        const auto ek = to.element->kind;
        if (ek == TK::Ratio || ek == TK::Float || ek == TK::List) {
          auto out = std::make_shared<std::vector<Value>>();
          out->reserve((*lp)->size());
          for (const auto& e : **lp) out->push_back(coerce(e, *to.element));
          return mk<ListPtr>(std::move(out));
        }
      }
      break;
    default:
      break;
  }
  return v;
}

bool values_equal(const Value& a, const Value& b);

// Three-way comparison of numbers; nullopt if the values are not both numbers.
std::optional<int> compare_numbers(const Value& a, const Value& b) {
  if (!is_number(a) || !is_number(b)) return std::nullopt;
  const bool fa = std::holds_alternative<double>(a.v);
  const bool fb = std::holds_alternative<double>(b.v);
  if (!fa && !fb) return detail::compare_ratio(*detail::as_ratio(*to_const(a)), *detail::as_ratio(*to_const(b)));
  const double x = *detail::as_double(*to_const(a));
  const double y = *detail::as_double(*to_const(b));
  return x < y ? -1 : (x > y ? 1 : 0);
}

bool values_equal(const Value& a, const Value& b) {
  if (const auto c = compare_numbers(a, b)) return *c == 0;
  if (a.v.index() != b.v.index()) return false;
  if (const auto* la = std::get_if<ListPtr>(&a.v)) {
    const auto& lb = std::get<ListPtr>(b.v);
    if ((*la)->size() != lb->size()) return false;
    for (std::size_t i = 0; i < (*la)->size(); ++i) {
      if (!values_equal((**la)[i], (*lb)[i])) return false;
    }
    return true;
  }
  if (const auto* ra = std::get_if<RangeValue>(&a.v)) {
    const auto& rb = std::get<RangeValue>(b.v);
    return ra->lo == rb.lo && ra->hi == rb.hi && ra->inclusive == rb.inclusive;
  }
  const auto ca = to_const(a);
  const auto cb = to_const(b);
  return ca && cb && *ca == *cb;
}

K base_op(K compound) {
  switch (compound) {
    case K::PlusEq: return K::Plus;
    case K::MinusEq: return K::Minus;
    case K::StarEq: return K::Star;
    case K::SlashEq: return K::Slash;
    default: return K::Percent;
  }
}

std::size_t code_points(const std::string& s) {
  std::size_t n = 0;
  for (const char c : s) n += (static_cast<unsigned char>(c) & 0xC0U) != 0x80U ? 1 : 0;
  return n;
}

// -- the evaluator ----------------------------------------------------------------------------

enum class Flow { Next, Break, Continue, Return, Halt };

struct Frame {
  std::vector<std::unordered_map<std::string, Value>> scopes;
  Value ret;
};

struct PartBuilder {
  core::Part part;
  std::int64_t cursor = 0;
};

struct TempoEntry {
  std::int64_t tick = 0;
  double bpm = 120.0;
  Span span;
};
struct MeterEntry {
  std::int64_t tick = 0;
  core::TimeSignature sig;
  Span span;
};

const StringLit* id_annotation(const Stmt& s) {
  for (const auto& a : s.annotations) {
    if (a.name == "id" && a.args.size() == 1) return std::get_if<StringLit>(&a.args[0]->node);
  }
  return nullptr;
}

class Evaluator {
 public:
  Evaluator(const Program& program, const SemanticResult& sema, const EvalOptions& options)
      : program_(program), sema_(sema), opt_(options) {}

  EvalResult run() {
    EvalResult res;
    res.project.name = opt_.project_name;
    if (sema_.has_errors()) {
      res.diagnostics.push_back(Diagnostic{Severity::Error, "eval.invalid-program",
                                           "the program has semantic errors and cannot be evaluated", Span{}});
      res.completed = false;
      return res;
    }
    project_ = &res.project;
    frames_.emplace_back();
    frames_.back().scopes.emplace_back();  // the program scope
    for (const auto& sym : sema_.info.symbols) {
      if (sym.kind == Symbol::Kind::Variable || sym.kind == Symbol::Kind::Constant) decl_types_[sym.span.offset] = sym.type;
    }
    for (const auto& s : program_.stmts) {
      if (const auto* fn = std::get_if<FnDecl>(&s->node)) {
        if (!fn->name.empty()) fns_[fn->name] = fn;
      }
    }
    for (const auto& s : program_.stmts) {
      (void)exec(*s);
      if (fatal_) break;
      halted_ = false;  // an error ends that statement only; later statements still run
    }
    finish(res);
    res.completed = !fatal_;
    res.diagnostics = std::move(diags_);
    return res;
  }

 private:
  const Program& program_;
  const SemanticResult& sema_;
  const EvalOptions& opt_;
  core::Project* project_ = nullptr;
  std::vector<Diagnostic> diags_;
  std::vector<Frame> frames_;
  std::unordered_map<std::string, const FnDecl*> fns_;
  std::unordered_map<std::uint32_t, Type> decl_types_;  // name offset -> type of each variable/constant
  bool halted_ = false;  // unwinding the current top-level statement
  bool fatal_ = false;   // a limit or cancellation: stop everything
  std::uint64_t steps_ = 0;
  std::uint64_t events_ = 0;

  // Where we are in the output.
  std::optional<std::size_t> track_;
  std::int64_t track_cursor_ = 0;
  std::vector<std::string> sections_;
  PartBuilder* part_ = nullptr;
  std::vector<TempoEntry> tempos_;
  std::vector<MeterEntry> meters_;

  // Identity and provenance context.
  std::vector<std::string> name_prefix_;
  std::vector<std::uint32_t> path_;
  std::optional<core::Vibrato> vibrato_;
  core::Expression expression_;
  std::vector<std::string> generators_;

  // -- errors and limits ----------------------------------------------------------------------

  void fail(std::string code, std::string message, Span span) {
    if (!halted_) diags_.push_back(Diagnostic{Severity::Error, std::move(code), std::move(message), span});
    halted_ = true;
  }
  void fatal(std::string code, std::string message, Span span) {
    if (!fatal_) diags_.push_back(Diagnostic{Severity::Error, std::move(code), std::move(message), span});
    halted_ = true;
    fatal_ = true;
  }
  void silent_halt() { halted_ = true; }

  bool step(Span at) {
    if (halted_) return false;
    if (++steps_ > opt_.limits.max_steps) {
      fatal("eval.step-limit", "the program ran for more than " + std::to_string(opt_.limits.max_steps) + " steps (runaway loop or recursion?)", at);
      return false;
    }
    if ((steps_ & 0xFFU) == 0 && opt_.stop.stop_requested()) {
      if (!fatal_) diags_.push_back(Diagnostic{Severity::Note, "eval.cancelled", "evaluation was cancelled", at});
      halted_ = true;
      fatal_ = true;
      return false;
    }
    return true;
  }

  // -- environment ----------------------------------------------------------------------------

  void push_scope() { frames_.back().scopes.emplace_back(); }
  void pop_scope() { frames_.back().scopes.pop_back(); }
  void define(const std::string& name, Value v) { frames_.back().scopes.back()[name] = std::move(v); }

  Value* find(const std::string& name) {
    auto& f = frames_.back();
    for (auto it = f.scopes.rbegin(); it != f.scopes.rend(); ++it) {
      if (const auto found = it->find(name); found != it->end()) return &found->second;
    }
    if (frames_.size() > 1) {  // callees see only the program scope, never the caller's locals
      auto& globals = frames_.front().scopes.front();
      if (const auto found = globals.find(name); found != globals.end()) return &found->second;
    }
    return nullptr;
  }

  const Type& type_of(const Expr& e) const {
    static const Type unknown;
    const auto it = sema_.info.expr_types.find(e.id.value);
    return it == sema_.info.expr_types.end() ? unknown : it->second;
  }

  // -- expressions ----------------------------------------------------------------------------

  Value eval(const Expr& e) {
    if (halted_) return {};
    return std::visit([&](const auto& n) { return eval_node(e, n); }, e.node);
  }

  Value eval_node(const Expr&, const IntLit& n) { return mk<std::int64_t>(n.value); }
  Value eval_node(const Expr&, const FloatLit& n) { return mk<double>(n.value); }
  Value eval_node(const Expr&, const StringLit& n) { return mk<std::string>(n.value); }
  Value eval_node(const Expr&, const NoteLit& n) { return mk<PitchValue>(PitchValue{n.midi}); }
  Value eval_node(const Expr&, const BoolLit& n) { return mk<bool>(n.value); }
  Value eval_node(const Expr&, const ErrorExpr&) {
    silent_halt();
    return {};
  }

  Value eval_node(const Expr& e, const NameExpr& n) {
    Value* slot = n.path.size() == 1 ? find(n.path[0]) : nullptr;
    if (!slot) {
      fail("eval.uninitialized", "'" + (n.path.empty() ? std::string() : n.path[0]) + "' has no value yet at this point", e.span);
      return {};
    }
    if (is_unit(*slot)) {  // left behind by an earlier failure: already reported
      silent_halt();
      return {};
    }
    return *slot;
  }

  Value eval_node(const Expr& e, const ListLit& n) {
    auto out = std::make_shared<std::vector<Value>>();
    if (n.elements.size() > opt_.limits.max_list_length) {
      fatal("eval.list-limit", "list is longer than the limit of " + std::to_string(opt_.limits.max_list_length), e.span);
      return {};
    }
    out->reserve(n.elements.size());
    for (const auto& el : n.elements) {
      out->push_back(eval(*el));
      if (halted_) return {};
    }
    return coerce(mk<ListPtr>(std::move(out)), type_of(e));
  }

  Value eval_node(const Expr& e, const UnaryExpr& n) {
    const Value v = eval(*n.operand);
    if (halted_) return {};
    const auto c = to_const(v);
    const auto r = c ? detail::fold_unary(n.op, *c) : std::nullopt;
    if (!r) {
      fail("eval.arithmetic-error", "arithmetic overflow", e.span);
      return {};
    }
    return from_const(*r);
  }

  Value eval_node(const Expr& e, const BinaryExpr& n) {
    const Value a = eval(*n.lhs);
    if (halted_) return {};
    if (n.op == K::AmpAmp || n.op == K::PipePipe) {  // short-circuit
      const bool left = std::get<bool>(a.v);
      if (n.op == K::AmpAmp ? !left : left) return mk<bool>(left);
      return eval(*n.rhs);
    }
    const Value b = eval(*n.rhs);
    if (halted_) return {};
    return binary(n.op, a, b, e.span);
  }

  Value binary(K op, const Value& a, const Value& b, Span at) {
    switch (op) {
      case K::EqEq: return mk<bool>(values_equal(a, b));
      case K::BangEq: return mk<bool>(!values_equal(a, b));
      case K::Lt: case K::LtEq: case K::Gt: case K::GtEq: {
        int c = 0;
        if (const auto n = compare_numbers(a, b)) c = *n;
        else if (const auto* pa = std::get_if<PitchValue>(&a.v)) c = pa->midi < std::get<PitchValue>(b.v).midi ? -1 : (pa->midi > std::get<PitchValue>(b.v).midi ? 1 : 0);
        else if (const auto* sa = std::get_if<std::string>(&a.v)) c = sa->compare(std::get<std::string>(b.v)) < 0 ? -1 : (*sa == std::get<std::string>(b.v) ? 0 : 1);
        return mk<bool>(op == K::Lt ? c < 0 : op == K::LtEq ? c <= 0 : op == K::Gt ? c > 0 : c >= 0);
      }
      default: break;
    }
    const auto ca = to_const(a);
    const auto cb = to_const(b);
    if (!ca || !cb) {
      fail("eval.internal", "unsupported operands", at);
      return {};
    }
    if (op == K::Slash || op == K::Percent) {
      const auto rb = detail::as_ratio(*cb);
      const auto db = detail::as_double(*cb);
      if ((rb && rb->num == 0) || (!rb && db && *db == 0.0)) {
        fail("eval.division-by-zero", "division by zero", at);
        return {};
      }
    }
    if (op == K::StarStar && std::holds_alternative<std::int64_t>(*ca) && std::holds_alternative<std::int64_t>(*cb) &&
        std::get<std::int64_t>(*cb) < 0) {
      fail("eval.negative-exponent", "an int raised to a negative power is not an int", at);
      return {};
    }
    const auto r = detail::fold_binary(op, *ca, *cb);
    if (!r) {
      fail("eval.arithmetic-error", "arithmetic overflow or invalid operation", at);
      return {};
    }
    return from_const(*r);
  }

  Value eval_node(const Expr& e, const RangeExpr& n) {
    const Value lo = eval(*n.lo);
    const Value hi = eval(*n.hi);
    if (halted_) return {};
    (void)e;
    return mk<RangeValue>(RangeValue{std::get<std::int64_t>(lo.v), std::get<std::int64_t>(hi.v), n.inclusive});
  }

  Value eval_node(const Expr& e, const IndexExpr& n) {
    const Value base = eval(*n.base);
    const Value idx = eval(*n.index);
    if (halted_) return {};
    const auto& list = *std::get<ListPtr>(base.v);
    const std::int64_t i = std::get<std::int64_t>(idx.v);
    if (i < 0 || static_cast<std::uint64_t>(i) >= list.size()) {
      fail("eval.index-out-of-range", "index " + std::to_string(i) + " is outside a list of " + std::to_string(list.size()) + " elements", e.span);
      return {};
    }
    return list[static_cast<std::size_t>(i)];
  }

  Value eval_node(const Expr&, const FieldExpr&) {
    silent_halt();
    return {};
  }

  Value eval_node(const Expr& e, const CallExpr& n) { return call(e, n, nullptr); }

  // -- calls ----------------------------------------------------------------------------------

  Value call(const Expr& e, const CallExpr& n, const Stmt* stmt) {
    const auto* callee = std::get_if<NameExpr>(&n.callee->node);
    if (!callee || callee->path.size() != 1) {
      silent_halt();
      return {};
    }
    std::vector<Value> args;
    args.reserve(n.args.size());
    for (const auto& a : n.args) {
      args.push_back(eval(*a));
      if (halted_) return {};
    }
    const std::string& name = callee->path[0];
    if (const auto it = fns_.find(name); it != fns_.end()) {
      const auto b = sema_.info.bindings.find(n.callee->id.value);
      const Symbol* sym = b == sema_.info.bindings.end() ? nullptr : &sema_.info.symbols[b->second];
      return invoke(*it->second, sym, std::move(args), e, stmt);
    }
    if (name == "len") {
      if (const auto* l = std::get_if<ListPtr>(&args[0].v)) return mk<std::int64_t>(static_cast<std::int64_t>((*l)->size()));
      return mk<std::int64_t>(static_cast<std::int64_t>(code_points(std::get<std::string>(args[0].v))));
    }
    if (name == "voice") {
      if (!track_) {
        fail("eval.voice-outside-track", "voice() must be called inside a track", e.span);
        return {};
      }
      project_->tracks[*track_].voicebank_id = std::get<std::string>(args[0].v);
      return {};
    }
    silent_halt();
    return {};
  }

  Value invoke(const FnDecl& fn, const Symbol* sym, std::vector<Value> args, const Expr& at, const Stmt* stmt) {
    if (!step(at.span)) return {};
    if (frames_.size() > opt_.limits.max_call_depth) {
      fatal("eval.call-depth", "calls are nested more than " + std::to_string(opt_.limits.max_call_depth) + " deep (runaway recursion?)", at.span);
      return {};
    }
    Frame frame;
    frame.scopes.emplace_back();
    for (std::size_t i = 0; i < fn.params.size() && i < args.size(); ++i) {
      Value v = std::move(args[i]);
      if (sym && i < sym->params.size()) v = coerce(std::move(v), sym->params[i]);
      frame.scopes.back()[fn.params[i].name] = std::move(v);
    }
    // Context for events: a pattern call extends the generation path and name prefix.
    std::size_t path_mark = path_.size();
    std::size_t prefix_mark = name_prefix_.size();
    if (fn.is_pattern) {
      const StringLit* id = stmt ? id_annotation(*stmt) : nullptr;
      if (id) {
        name_prefix_.push_back(id->value);
      } else {
        path_.push_back(kCallMarker);
        path_.push_back(static_cast<std::uint32_t>(at.id.value >> 32));
        path_.push_back(static_cast<std::uint32_t>(at.id.value & 0xFFFFFFFFULL));
      }
      generators_.push_back("pattern " + fn.name);
    }
    frames_.push_back(std::move(frame));
    for (const auto& s : fn.body.stmts) {
      const Flow f = exec(*s);
      if (f == Flow::Return || f == Flow::Halt) break;
    }
    Value ret = std::move(frames_.back().ret);
    frames_.pop_back();
    if (fn.is_pattern) {
      generators_.pop_back();
      name_prefix_.resize(prefix_mark);
      path_.resize(path_mark);
    }
    if (halted_) return {};
    return sym ? coerce(std::move(ret), sym->type) : ret;
  }

  // -- statements -----------------------------------------------------------------------------

  Flow exec_stmts(const std::vector<StmtPtr>& stmts) {
    for (const auto& s : stmts) {
      const Flow f = exec(*s);
      if (f != Flow::Next) return f;
    }
    return Flow::Next;
  }

  Flow exec_block(const Block& b) {
    push_scope();
    const Flow f = exec_stmts(b.stmts);
    pop_scope();
    return f;
  }

  Flow exec(const Stmt& s) {
    if (!step(s.span)) return Flow::Halt;
    // @vibrato holds for everything the statement produces, including calls it makes.
    const auto outer_vibrato = vibrato_;
    const auto outer_expression = expression_;
    for (const auto& a : s.annotations) {
      if (a.name == "vibrato" && !apply_vibrato(a)) return Flow::Halt;
      if ((a.name == "volume" || a.name == "velocity" || a.name == "flags" || a.name == "pan") && !apply_expression(a)) return Flow::Halt;
    }
    const Flow f = std::visit([&](const auto& n) { return exec_node(s, n); }, s.node);
    vibrato_ = outer_vibrato;
    expression_ = outer_expression;
    return halted_ ? Flow::Halt : f;
  }

  bool apply_expression(const Annotation& a) {
    if (a.args.size() != 1) return true;  // sema reports this
    const Value value = eval(*a.args[0]);
    if (halted_) return false;
    if (a.name == "flags") {
      const auto* text = std::get_if<std::string>(&value.v);
      const bool ok = text && text->size() <= 64 &&
                      std::all_of(text->begin(), text->end(), [](unsigned char c) { return c > 32 && c < 127 && c != '"'; });
      if (!ok) {
        fail("eval.invalid-flags", "@flags needs at most 64 printable ASCII characters without spaces or quotes", a.span);
        return false;
      }
      expression_.flags = *text;
      return true;
    }
    const auto c = to_const(value);
    const auto number = c ? detail::as_double(*c) : std::nullopt;
    if (a.name == "pan") {
      if (!number || !(*number >= -100 && *number <= 100)) {
        fail("eval.invalid-expression", "@pan needs a number from -100 (left) to 100 (right)", a.span);
        return false;
      }
      expression_.pan = *number;
      return true;
    }
    if (!number || !(*number >= 0 && *number <= 200)) {
      fail("eval.invalid-expression", "@" + a.name + " needs a number from 0 to 200", a.span);
      return false;
    }
    (a.name == "volume" ? expression_.volume : expression_.velocity) = *number;
    return true;
  }

  bool apply_vibrato(const Annotation& a) {
    core::Vibrato v;
    double* const fields[] = {&v.depth_cents, &v.rate_hz, &v.delay_s};
    for (std::size_t i = 0; i < a.args.size() && i < 3; ++i) {
      const Value value = eval(*a.args[i]);
      if (halted_) return false;
      const auto c = to_const(value);
      const auto number = c ? detail::as_double(*c) : std::nullopt;
      if (!number) {
        fail("eval.invalid-vibrato", "@vibrato takes numbers", a.args[i]->span);
        return false;
      }
      *fields[i] = *number;
    }
    if (!(v.depth_cents >= 0 && v.depth_cents <= 200) || !(v.rate_hz >= 0.1 && v.rate_hz <= 20) ||
        !(v.delay_s >= 0 && v.delay_s <= 10)) {
      fail("eval.invalid-vibrato", "@vibrato needs a depth of 0..200 cents, a rate of 0.1..20 Hz and a delay of 0..10 s", a.span);
      return false;
    }
    if (v.depth_cents > 0) vibrato_ = v;
    else vibrato_.reset();  // depth 0 switches an inherited vibrato off
    return true;
  }

  Flow exec_node(const Stmt&, const EmptyStmt&) { return Flow::Next; }
  Flow exec_node(const Stmt&, const ErrorStmt&) {
    silent_halt();
    return Flow::Halt;
  }

  Flow exec_node(const Stmt&, const LetStmt& n) {
    Value v = n.init ? eval(*n.init) : Value{};
    if (!n.name.empty()) {
      if (halted_) {
        define(n.name, Value{});  // poison: later reads stop quietly instead of cascading
      } else {
        define(n.name, coerce(std::move(v), declared_type(n)));
      }
    }
    return Flow::Next;
  }

  // The declared (or inferred) type of a variable, by the position of its name.
  const Type& declared_type(const LetStmt& n) const {
    const auto it = decl_types_.find(n.name_span.offset);
    return it != decl_types_.end() ? it->second : type_of(*n.init);
  }

  Flow exec_node(const Stmt&, const AssignStmt& n) {
    std::vector<const Expr*> index_exprs;
    const Expr* e = n.target.get();
    while (const auto* ix = std::get_if<IndexExpr>(&e->node)) {
      index_exprs.push_back(ix->index.get());
      e = ix->base.get();
    }
    std::reverse(index_exprs.begin(), index_exprs.end());
    const auto* root = std::get_if<NameExpr>(&e->node);
    if (!root || root->path.size() != 1) {
      silent_halt();
      return Flow::Halt;
    }
    std::vector<std::int64_t> indices;
    for (const Expr* ie : index_exprs) {
      const Value iv = eval(*ie);
      if (halted_) return Flow::Halt;
      indices.push_back(std::get<std::int64_t>(iv.v));
    }
    const Value rhs = eval(*n.value);
    if (halted_) return Flow::Halt;
    Value* slot = find(root->path[0]);  // looked up last: evaluating the operands may grow the frame stack
    if (!slot || is_unit(*slot)) {
      fail("eval.uninitialized", "'" + root->path[0] + "' has no value yet at this point", e->span);
      return Flow::Halt;
    }
    for (const std::int64_t i : indices) {
      auto& lp = std::get<ListPtr>(slot->v);
      if (lp.use_count() > 1) lp = std::make_shared<std::vector<Value>>(*lp);  // copy on write
      if (i < 0 || static_cast<std::uint64_t>(i) >= lp->size()) {
        fail("eval.index-out-of-range", "index " + std::to_string(i) + " is outside a list of " + std::to_string(lp->size()) + " elements", n.target->span);
        return Flow::Halt;
      }
      slot = &(*lp)[static_cast<std::size_t>(i)];
    }
    Value result = n.op == K::Eq ? rhs : binary(base_op(n.op), *slot, rhs, n.target->span);
    if (halted_) return Flow::Halt;
    *slot = coerce(std::move(result), type_of(*n.target));
    return Flow::Next;
  }

  Flow exec_node(const Stmt& s, const ExprStmt& n) {
    if (!n.expr) return Flow::Next;
    if (const auto* c = std::get_if<CallExpr>(&n.expr->node)) {
      (void)call(*n.expr, *c, &s);
    } else {
      (void)eval(*n.expr);
    }
    return Flow::Next;
  }

  Flow exec_node(const Stmt&, const BlockStmt& n) { return exec_block(n.block); }

  Flow exec_node(const Stmt&, const IfStmt& n) {
    const Value c = eval(*n.cond);
    if (halted_) return Flow::Halt;
    if (std::get<bool>(c.v)) return exec_block(n.then_block);
    if (n.else_branch) return exec(*n.else_branch);
    return Flow::Next;
  }

  // Loops share this: the body runs once per iteration, with the iteration index in the
  // generation path so each iteration's events have their own identity.
  struct LoopContext {
    std::size_t prefix_mark, path_mark, gen_mark;
  };
  LoopContext enter_loop(const Stmt& s, const std::string& label) {
    LoopContext c{name_prefix_.size(), path_.size(), generators_.size()};
    if (const StringLit* id = id_annotation(s)) name_prefix_.push_back(id->value);
    generators_.push_back(label);
    path_.push_back(0);  // slot for the iteration index
    return c;
  }
  void leave_loop(const LoopContext& c) {
    name_prefix_.resize(c.prefix_mark);
    path_.resize(c.path_mark);
    generators_.resize(c.gen_mark);
  }

  Flow exec_node(const Stmt& s, const WhileStmt& n) {
    const LoopContext ctx = enter_loop(s, "while");
    Flow result = Flow::Next;
    for (std::uint32_t i = 0;; ++i) {
      if (!step(s.span)) { result = Flow::Halt; break; }
      const Value c = eval(*n.cond);
      if (halted_) { result = Flow::Halt; break; }
      if (!std::get<bool>(c.v)) break;
      path_.back() = i;
      const Flow f = exec_block(n.body);
      if (f == Flow::Break) break;
      if (f == Flow::Return || f == Flow::Halt) { result = f; break; }
    }
    leave_loop(ctx);
    return result;
  }

  Flow exec_node(const Stmt& s, const ForStmt& n) {
    const Value it = eval(*n.iterable);
    if (halted_) return Flow::Halt;
    const LoopContext ctx = enter_loop(s, "for " + n.var);
    Flow result = Flow::Next;
    auto run_body = [&](std::uint32_t index, Value item) -> bool {  // false = stop looping
      if (!step(s.span)) { result = Flow::Halt; return false; }
      path_.back() = index;
      push_scope();
      define(n.var, std::move(item));
      const Flow f = exec_block(n.body);
      pop_scope();
      if (f == Flow::Break) return false;
      if (f == Flow::Return || f == Flow::Halt) { result = f; return false; }
      return true;
    };
    if (const auto* r = std::get_if<RangeValue>(&it.v)) {
      std::uint32_t index = 0;
      for (std::int64_t v = r->lo; r->inclusive ? v <= r->hi : v < r->hi; ++v, ++index) {
        if (!run_body(index, mk<std::int64_t>(v))) break;
        if (v == std::numeric_limits<std::int64_t>::max()) break;
      }
    } else if (const auto* l = std::get_if<ListPtr>(&it.v)) {
      const ListPtr snapshot = *l;  // iterate a snapshot: the body may reassign the list
      for (std::size_t i = 0; i < snapshot->size(); ++i) {
        if (!run_body(static_cast<std::uint32_t>(i), (*snapshot)[i])) break;
      }
    }
    leave_loop(ctx);
    return result;
  }

  Flow exec_node(const Stmt&, const ReturnStmt& n) {
    if (n.value) {
      Value v = eval(*n.value);
      if (halted_) return Flow::Halt;
      frames_.back().ret = std::move(v);
    }
    return Flow::Return;
  }
  Flow exec_node(const Stmt&, const BreakStmt&) { return Flow::Break; }
  Flow exec_node(const Stmt&, const ContinueStmt&) { return Flow::Continue; }
  Flow exec_node(const Stmt&, const FnDecl&) { return Flow::Next; }  // declarations are hoisted

  // -- musical statements ---------------------------------------------------------------------

  std::int64_t position() const {
    if (part_) return part_->part.start.value + part_->cursor;
    return track_ ? track_cursor_ : 0;
  }

  Flow exec_node(const Stmt& s, const TempoStmt& n) {
    const Value v = eval(*n.value);
    if (halted_) return Flow::Halt;
    const auto bpm = detail::as_double(*to_const(v));
    if (!bpm || !(*bpm > 0.0) || *bpm > 1000.0) {
      fail("eval.invalid-tempo", "tempo must be greater than 0 and at most 1000 BPM", n.value->span);
      return Flow::Halt;
    }
    tempos_.push_back(TempoEntry{position(), *bpm, s.span});
    return Flow::Next;
  }

  Flow exec_node(const Stmt& s, const MeterStmt& n) {
    const auto* b = std::get_if<BinaryExpr>(&n.value->node);  // sema guarantees int literal / int literal
    const auto* num = b ? std::get_if<IntLit>(&b->lhs->node) : nullptr;
    const auto* den = b ? std::get_if<IntLit>(&b->rhs->node) : nullptr;
    if (!num || !den) {
      silent_halt();
      return Flow::Halt;
    }
    core::TimeSignature sig;
    sig.numerator = static_cast<std::uint32_t>(num->value);
    sig.denominator = static_cast<std::uint32_t>(den->value);
    meters_.push_back(MeterEntry{position(), sig, s.span});
    return Flow::Next;
  }

  std::optional<core::Ticks> to_ticks(const Value& v, Span at) {
    const auto c = to_const(v);
    const auto r = c ? detail::as_ratio(*c) : std::nullopt;
    if (!r) {
      fail("eval.invalid-duration", "a duration must be an int or a ratio", at);
      return std::nullopt;
    }
    if (r->num <= 0) {
      fail("eval.invalid-duration", "a duration must be greater than zero", at);
      return std::nullopt;
    }
    if (r->num > kMaxTicks / kTicksPerWhole) {
      fail("eval.time-overflow", "duration is too long", at);
      return std::nullopt;
    }
    const std::int64_t scaled = r->num * kTicksPerWhole;
    if (scaled % r->den != 0) {
      fail("eval.duration-not-on-tick",
           "this duration does not fall on a tick (a whole note is " + std::to_string(kTicksPerWhole) +
               " ticks); use a duration like 1/16, 1/12 or 1/5",
           at);
      return std::nullopt;
    }
    return core::Ticks{scaled / r->den};
  }

  bool advance(std::int64_t ticks, Span at) {
    if (part_->cursor > kMaxTicks - ticks) {
      fail("eval.time-overflow", "the part is too long", at);
      return false;
    }
    part_->cursor += ticks;
    return true;
  }

  core::EventIdentity identity_for(const Stmt& s) const {
    if (const StringLit* id = id_annotation(s)) {
      std::string name;
      for (const auto& p : name_prefix_) name += p + "/";
      name += id->value;
      if (auto named = core::EventIdentity::named(std::move(name))) {
        named->path = path_;
        return *named;
      }
    }
    return core::EventIdentity::from_source(core::SyntaxNodeId{s.id.value}, path_);
  }

  Flow exec_node(const Stmt& s, const NoteStmt& n) {
    const Value pitch = eval(*n.pitch);
    const Value duration = eval(*n.duration);
    Value lyric;
    if (n.lyric) lyric = eval(*n.lyric);
    if (halted_) return Flow::Halt;
    std::int64_t midi = 0;
    if (const auto* p = std::get_if<PitchValue>(&pitch.v)) midi = p->midi;
    else midi = std::get<std::int64_t>(pitch.v);
    if (midi < 0 || midi > 127) {
      fail("eval.pitch-out-of-range", "pitch " + std::to_string(midi) + " is outside the MIDI range 0..127", n.pitch->span);
      return Flow::Halt;
    }
    const auto ticks = to_ticks(duration, n.duration->span);
    if (!ticks) return Flow::Halt;
    if (++events_ > opt_.limits.max_events) {
      fatal("eval.event-limit", "more than " + std::to_string(opt_.limits.max_events) + " events were generated", s.span);
      return Flow::Halt;
    }
    core::Note note;
    note.identity = identity_for(s);
    note.provenance.origin = generators_.empty() ? core::Provenance::Origin::Authored : core::Provenance::Origin::Generated;
    note.provenance.location = core::SourceLocation{opt_.file, s.span.line, s.span.column};
    if (!generators_.empty()) {
      std::string chain;
      for (const auto& g : generators_) chain += (chain.empty() ? "" : " > ") + g;
      note.provenance.generator = std::move(chain);
    }
    note.start = core::Ticks{part_->cursor};
    note.duration = *ticks;
    note.midi_note = static_cast<int>(midi);
    if (const auto* l = std::get_if<std::string>(&lyric.v)) note.lyric = *l;
    note.vibrato = vibrato_;
    note.expression = expression_;
    part_->part.notes.push_back(std::move(note));
    return advance(ticks->value, n.duration->span) ? Flow::Next : Flow::Halt;
  }

  Flow exec_node(const Stmt&, const RestStmt& n) {
    const Value duration = eval(*n.duration);
    if (halted_) return Flow::Halt;
    const auto ticks = to_ticks(duration, n.duration->span);
    if (!ticks) return Flow::Halt;
    return advance(ticks->value, n.duration->span) ? Flow::Next : Flow::Halt;
  }

  Flow exec_node(const Stmt& s, const ContainerDecl& n) {
    const std::size_t prefix_mark = name_prefix_.size();
    if (const StringLit* id = id_annotation(s)) name_prefix_.push_back(id->value);
    Flow result = Flow::Next;
    switch (n.kind) {
      case ContainerDecl::Kind::Track: {
        const auto saved_track = track_;
        const auto saved_cursor = track_cursor_;
        auto saved_sections = std::move(sections_);
        sections_.clear();
        project_->tracks.push_back(core::Track{n.name, std::nullopt, {}});
        track_ = project_->tracks.size() - 1;
        track_cursor_ = 0;
        result = exec_block(n.body);
        track_ = saved_track;
        track_cursor_ = saved_cursor;
        sections_ = std::move(saved_sections);
        break;
      }
      case ContainerDecl::Kind::Section:
        sections_.push_back(n.name);
        result = exec_block(n.body);
        sections_.pop_back();
        break;
      case ContainerDecl::Kind::Part: {
        PartBuilder pb;
        for (const auto& sec : sections_) pb.part.name += sec + "/";
        pb.part.name += n.name;
        pb.part.start = core::Ticks{track_cursor_};
        PartBuilder* saved = part_;
        part_ = &pb;
        result = exec_block(n.body);
        part_ = saved;
        pb.part.duration = core::Ticks{pb.cursor};
        track_cursor_ += pb.cursor;  // parts follow one another, even a part cut short by an error
        if (track_) project_->tracks[*track_].parts.push_back(std::move(pb.part));
        break;
      }
    }
    name_prefix_.resize(prefix_mark);
    return result;
  }

  // -- tempo and meter maps -------------------------------------------------------------------

  void finish(EvalResult& res) {
    build_tempo(res.project);
    build_meter(res.project);
    for (const auto& d : core::validate(res.project)) {
      diags_.push_back(Diagnostic{Severity::Error, "eval.invalid-model", d.message, Span{}});
    }
  }

  void build_tempo(core::Project& project) {
    std::stable_sort(tempos_.begin(), tempos_.end(), [](const TempoEntry& a, const TempoEntry& b) { return a.tick < b.tick; });
    std::vector<core::TempoChange> changes{{core::Ticks{0}, 120.0}};
    bool default_first = true;
    for (const auto& t : tempos_) {
      if (t.tick == changes.back().at.value) {
        if (default_first || changes.back().bpm == t.bpm) {
          changes.back().bpm = t.bpm;
          default_first = false;
        } else {
          diags_.push_back(Diagnostic{Severity::Error, "eval.tempo-conflict", "two different tempos are set at the same position", t.span});
        }
        continue;
      }
      changes.push_back(core::TempoChange{core::Ticks{t.tick}, t.bpm});
    }
    if (auto map = core::TempoMap::create(std::move(changes))) project.tempo = std::move(*map);
  }

  void build_meter(core::Project& project) {
    std::stable_sort(meters_.begin(), meters_.end(), [](const MeterEntry& a, const MeterEntry& b) { return a.tick < b.tick; });
    std::vector<core::TimeSignatureChange> changes{{0, core::TimeSignature{4, 4}}};
    bool default_first = true;
    for (const auto& m : meters_) {
      auto map = core::TimeSignatureMap::create(changes);
      if (!map) break;
      const auto pos = map->to_bar_beat_tick(core::Ticks{m.tick});
      if (pos.beat != 0 || pos.tick != 0) {
        diags_.push_back(Diagnostic{Severity::Error, "eval.meter-not-on-barline",
                                    "a meter change must start on a bar line, but this position is at bar " + std::to_string(pos.bar + 1) + ", beat " +
                                        std::to_string(pos.beat + 1),
                                    m.span});
        continue;
      }
      if (pos.bar == changes.back().bar) {
        if (default_first || changes.back().signature == m.sig) {
          changes.back().signature = m.sig;
          default_first = false;
        } else {
          diags_.push_back(Diagnostic{Severity::Error, "eval.meter-conflict", "two different meters are set at the same position", m.span});
        }
        continue;
      }
      changes.push_back(core::TimeSignatureChange{pos.bar, m.sig});
    }
    if (auto map = core::TimeSignatureMap::create(std::move(changes))) project.meter = std::move(*map);
  }
};

}  // namespace

EvalResult evaluate(const Program& program, const SemanticResult& sema, const EvalOptions& options) {
  return Evaluator(program, sema, options).run();
}

}  // namespace lvce::lang
