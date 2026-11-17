#include <lvce/lang/parser.hpp>

#include <initializer_list>

namespace lvce::lang {

bool ParseResult::has_errors() const noexcept {
  for (const auto& d : diagnostics) {
    if (d.severity == Severity::Error) return true;
  }
  return false;
}

namespace {

using K = TokenKind;
constexpr int kMaxDepth = 128;

bool starts_statement(K k) {
  switch (k) {
    case K::KwLet: case K::KwConst: case K::KwFn: case K::KwPattern: case K::KwTrack: case K::KwPart:
    case K::KwSection: case K::KwTempo: case K::KwMeter: case K::KwNote: case K::KwRest: case K::KwIf:
    case K::KwFor: case K::KwWhile: case K::KwReturn: case K::KwBreak: case K::KwContinue:
      return true;
    default:
      return false;
  }
}

bool is_reserved(K k) {
  return k == K::KwMatch || k == K::KwEnum || k == K::KwModule || k == K::KwUse || k == K::KwType;
}

bool is_assign_op(K k) {
  return k == K::Eq || k == K::PlusEq || k == K::MinusEq || k == K::StarEq || k == K::SlashEq ||
         k == K::PercentEq;
}

class Parser {
 public:
  Parser(std::string_view src, const LexResult& lexed) : src_(src), diags_(lexed.diagnostics) {
    bool after_error = false;
    for (const auto& t : lexed.tokens) {
      if (t.kind == K::Error) {  // already diagnosed by the lexer
        after_error = true;
        continue;
      }
      if (is_comment(t.kind)) continue;
      toks_.push_back(t);
      after_error_.push_back(after_error);
      after_error = false;
    }
    if (toks_.empty() || toks_.back().kind != K::EndOfFile) {
      Token eof;
      eof.kind = K::EndOfFile;
      eof.span = Span{static_cast<std::uint32_t>(src.size()), 0, 1, 1};
      toks_.push_back(eof);
      after_error_.push_back(false);
    }
  }

  ParseResult run() {
    ParseResult result;
    while (!at(K::EndOfFile)) {
      if (at(K::RBrace)) {
        report("parse.unmatched-brace", "unmatched '}'");
        advance();
        panic_ = false;
        continue;
      }
      result.program.stmts.push_back(parse_statement());
    }
    result.diagnostics = std::move(diags_);
    return result;
  }

 private:
  std::string_view src_;
  std::vector<Token> toks_;
  std::vector<bool> after_error_;
  std::vector<Diagnostic> diags_;
  std::size_t pos_ = 0;
  std::uint64_t next_id_ = 1;
  std::uint32_t prev_end_ = 0;
  K prev_kind_ = K::EndOfFile;
  bool panic_ = false;    // a diagnostic was reported in the current statement
  bool aborted_ = false;  // gave up (nesting too deep)
  int depth_ = 0;

  // -- token access ---------------------------------------------------------------------------

  [[nodiscard]] const Token& cur() const { return toks_[pos_]; }
  [[nodiscard]] K kind() const { return toks_[pos_].kind; }
  [[nodiscard]] bool at(K k) const { return kind() == k; }
  [[nodiscard]] Span cur_span() const { return toks_[pos_].span; }
  [[nodiscard]] std::string text() const { return std::string(cur().text(src_)); }
  [[nodiscard]] NodeId id() { return NodeId{next_id_++}; }

  void advance() {
    if (at(K::EndOfFile)) return;
    prev_end_ = cur_span().end();
    prev_kind_ = kind();
    ++pos_;
  }

  bool accept(K k) {
    if (!at(k)) return false;
    advance();
    return true;
  }

  [[nodiscard]] Span span_from(Span start) const {
    start.length = prev_end_ > start.offset ? prev_end_ - start.offset : 0;
    return start;
  }

  [[nodiscard]] std::string describe() const {
    if (at(K::Identifier)) return "identifier '" + text() + "'";
    return std::string(to_string(kind()));
  }

  // -- diagnostics ----------------------------------------------------------------------------

  // At most one diagnostic per statement (the first is the useful one), and none for a token
  // right after a lexer error, which was already reported.
  void report_at(Span span, std::string code, std::string message, bool suppress_cascade) {
    const bool quiet = panic_ || aborted_ || (suppress_cascade && after_error_[pos_]);
    panic_ = true;
    if (quiet) return;
    diags_.push_back(Diagnostic{Severity::Error, std::move(code), std::move(message), span});
  }
  void report(std::string code, std::string message) { report_at(cur_span(), std::move(code), std::move(message), true); }

  bool expect(K k, const char* what) {
    if (accept(k)) return true;
    report("parse.expected-token", std::string("expected ") + what + ", found " + describe());
    return false;
  }

  // -- depth guard ----------------------------------------------------------------------------

  struct Depth {
    Parser& p;
    bool ok;
    explicit Depth(Parser& parser) : p(parser), ok(parser.enter()) {}
    ~Depth() { --p.depth_; }
    Depth(const Depth&) = delete;
    Depth& operator=(const Depth&) = delete;
  };

  bool enter() {
    ++depth_;
    if (aborted_) return false;
    if (depth_ > kMaxDepth) {
      diags_.push_back(Diagnostic{Severity::Error, "parse.too-deeply-nested",
                                  "nesting is too deep (limit " + std::to_string(kMaxDepth) + ")", cur_span()});
      aborted_ = true;
      pos_ = toks_.size() - 1;  // give up on the rest of the file
      return false;
    }
    return true;
  }

  // -- node construction ----------------------------------------------------------------------

  ExprPtr make_expr(Span start, ExprNode node) {
    auto e = std::make_unique<Expr>();
    e->id = id();
    e->span = span_from(start);
    e->node = std::move(node);
    return e;
  }

  ExprPtr error_expr() {
    Span s = cur_span();
    s.length = 0;
    auto e = std::make_unique<Expr>();
    e->id = id();
    e->span = s;
    e->node = ErrorExpr{};
    return e;
  }

  // -- types ----------------------------------------------------------------------------------

  TypePtr parse_type() {
    Depth guard(*this);
    auto t = std::make_unique<TypeExpr>();
    t->id = id();
    const Span start = cur_span();
    if (!guard.ok) return t;
    if (at(K::Identifier) || at(K::KwNote)) {  // `note` is both a statement keyword and a type name
      t->path.push_back(text());
      advance();
      while (at(K::ColonColon)) {
        advance();
        if (!at(K::Identifier)) {
          report("parse.expected-identifier", "expected identifier after '::', found " + describe());
          break;
        }
        t->path.push_back(text());
        advance();
      }
    } else if (accept(K::LBracket)) {
      t->element = parse_type();
      expect(K::RBracket, "']'");
    } else {
      report("parse.expected-type", "expected a type, found " + describe());
    }
    t->span = span_from(start);
    return t;
  }

  // -- expressions ----------------------------------------------------------------------------

  ExprPtr parse_expr() {
    Depth guard(*this);
    if (!guard.ok) return error_expr();
    return parse_range();
  }

  ExprPtr parse_range() {
    const Span start = cur_span();
    ExprPtr lo = parse_or();
    if (at(K::DotDot) || at(K::DotDotEq)) {
      const bool inclusive = at(K::DotDotEq);
      advance();
      ExprPtr hi = parse_or();
      return make_expr(start, RangeExpr{inclusive, std::move(lo), std::move(hi)});
    }
    return lo;
  }

  template <class Next>
  ExprPtr left_assoc(Next next, std::initializer_list<K> ops) {
    const Span start = cur_span();
    ExprPtr lhs = next();
    for (;;) {
      bool match = false;
      for (const K op : ops) match = match || at(op);
      if (!match) return lhs;
      const K op = kind();
      advance();
      ExprPtr rhs = next();
      lhs = make_expr(start, BinaryExpr{op, std::move(lhs), std::move(rhs)});
    }
  }

  ExprPtr parse_or() { return left_assoc([this] { return parse_and(); }, {K::PipePipe}); }
  ExprPtr parse_and() { return left_assoc([this] { return parse_equality(); }, {K::AmpAmp}); }
  ExprPtr parse_equality() { return left_assoc([this] { return parse_comparison(); }, {K::EqEq, K::BangEq}); }
  ExprPtr parse_comparison() {
    return left_assoc([this] { return parse_additive(); }, {K::Lt, K::LtEq, K::Gt, K::GtEq});
  }
  ExprPtr parse_additive() { return left_assoc([this] { return parse_multiplicative(); }, {K::Plus, K::Minus}); }
  ExprPtr parse_multiplicative() {
    return left_assoc([this] { return parse_unary(); }, {K::Star, K::Slash, K::Percent});
  }

  ExprPtr parse_unary() {
    Depth guard(*this);
    if (!guard.ok) return error_expr();
    if (at(K::Minus) || at(K::Bang)) {
      const Span start = cur_span();
      const K op = kind();
      advance();
      ExprPtr operand = parse_unary();
      return make_expr(start, UnaryExpr{op, std::move(operand)});
    }
    return parse_power();
  }

  // `**` is right-associative and binds tighter than a unary minus on its left: -2 ** 2 == -(2 ** 2).
  ExprPtr parse_power() {
    const Span start = cur_span();
    ExprPtr base = parse_postfix();
    if (at(K::StarStar)) {
      advance();
      ExprPtr exponent = parse_unary();
      return make_expr(start, BinaryExpr{K::StarStar, std::move(base), std::move(exponent)});
    }
    return base;
  }

  std::vector<ExprPtr> parse_list_items(K close, const char* close_text) {
    std::vector<ExprPtr> items;
    while (!at(close) && !at(K::EndOfFile)) {
      items.push_back(parse_expr());
      if (panic_ || !accept(K::Comma)) break;
    }
    expect(close, close_text);
    return items;
  }

  ExprPtr parse_postfix() {
    const Span start = cur_span();
    ExprPtr e = parse_primary();
    for (;;) {
      // Only names and results of calls/indexing/field access can be called or indexed. Literals
      // cannot, which keeps `note C4 (1/4);` from being read as the call `C4(1/4)`.
      const bool callable = std::holds_alternative<NameExpr>(e->node) || std::holds_alternative<FieldExpr>(e->node) ||
                            std::holds_alternative<CallExpr>(e->node) || std::holds_alternative<IndexExpr>(e->node);
      if (callable && at(K::LParen)) {
        advance();
        auto args = parse_list_items(K::RParen, "')'");
        e = make_expr(start, CallExpr{std::move(e), std::move(args)});
      } else if (callable && at(K::LBracket)) {
        advance();
        ExprPtr index = parse_expr();
        expect(K::RBracket, "']'");
        e = make_expr(start, IndexExpr{std::move(e), std::move(index)});
      } else if (at(K::Dot)) {
        advance();
        std::string name;
        if (at(K::Identifier)) {
          name = text();
          advance();
        } else {
          report("parse.expected-identifier", "expected a field name after '.', found " + describe());
        }
        e = make_expr(start, FieldExpr{std::move(e), std::move(name)});
      } else {
        return e;
      }
    }
  }

  ExprPtr parse_primary() {
    const Span start = cur_span();
    switch (kind()) {
      case K::IntLiteral: {
        const auto v = std::get<std::int64_t>(cur().value);
        advance();
        return make_expr(start, IntLit{v});
      }
      case K::FloatLiteral: {
        const auto v = std::get<double>(cur().value);
        advance();
        return make_expr(start, FloatLit{v});
      }
      case K::StringLiteral: {
        auto v = std::get<std::string>(cur().value);
        advance();
        return make_expr(start, StringLit{std::move(v)});
      }
      case K::NoteLiteral: {
        const auto v = std::get<std::int64_t>(cur().value);
        advance();
        return make_expr(start, NoteLit{static_cast<int>(v)});
      }
      case K::KwTrue:
      case K::KwFalse: {
        const bool v = at(K::KwTrue);
        advance();
        return make_expr(start, BoolLit{v});
      }
      case K::Identifier: {
        NameExpr name;
        name.path.push_back(text());
        advance();
        while (at(K::ColonColon)) {
          advance();
          if (!at(K::Identifier)) {
            report("parse.expected-identifier", "expected identifier after '::', found " + describe());
            break;
          }
          name.path.push_back(text());
          advance();
        }
        return make_expr(start, std::move(name));
      }
      case K::LParen: {
        advance();
        ExprPtr inner = parse_expr();
        expect(K::RParen, "')'");
        return inner;
      }
      case K::LBracket: {
        advance();
        auto items = parse_list_items(K::RBracket, "']'");
        return make_expr(start, ListLit{std::move(items)});
      }
      default:
        report("parse.expected-expression", "expected an expression, found " + describe());
        return error_expr();
    }
  }

  // -- statements -----------------------------------------------------------------------------

  Annotation parse_annotation() {
    Annotation a;
    a.id = id();
    const Span start = cur_span();
    advance();  // '@'
    if (at(K::Identifier)) {
      a.name = text();
      advance();
    } else {
      report("parse.expected-identifier", "expected an annotation name after '@', found " + describe());
    }
    if (at(K::LParen)) {
      advance();
      a.args = parse_list_items(K::RParen, "')'");
    }
    a.span = span_from(start);
    return a;
  }

  Block parse_block() {
    Block b;
    b.id = id();
    const Span open = cur_span();
    if (!expect(K::LBrace, "'{'")) {
      b.span = open;
      b.span.length = 0;
      return b;
    }
    while (!at(K::RBrace) && !at(K::EndOfFile)) b.stmts.push_back(parse_statement());
    if (at(K::EndOfFile) && !aborted_) {
      const bool first = !panic_;
      expect(K::RBrace, "'}'");
      if (first) {
        diags_.push_back(Diagnostic{Severity::Note, "parse.block-opened-here", "this '{' is never closed", open});
      }
    } else {
      accept(K::RBrace);
    }
    b.span = span_from(open);
    return b;
  }

  // Skips to a point where parsing can resume: just after a ';' or a balanced '{...}' group, just
  // before a '}' that closes an enclosing block, or just before a keyword that starts a statement.
  void synchronize() {
    if (prev_kind_ == K::Semicolon || prev_kind_ == K::RBrace) return;  // the statement did end
    int depth = 0;
    while (!at(K::EndOfFile)) {
      const K k = kind();
      if (depth == 0) {
        if (k == K::Semicolon) {
          advance();
          return;
        }
        if (k == K::RBrace || starts_statement(k)) return;
      }
      if (k == K::LBrace) {
        ++depth;
      } else if (k == K::RBrace) {
        if (--depth == 0) {
          advance();
          return;
        }
      }
      advance();
    }
  }

  StmtPtr make_stmt(Span start, std::vector<Annotation> annotations, StmtNode node) {
    auto s = std::make_unique<Stmt>();
    s->id = id();
    s->span = span_from(start);
    s->annotations = std::move(annotations);
    s->node = std::move(node);
    return s;
  }

  StmtPtr parse_statement() {
    Depth guard(*this);
    const Span start = cur_span();
    const std::size_t start_pos = pos_;
    if (!guard.ok) return make_stmt(start, {}, ErrorStmt{});
    panic_ = false;
    std::vector<Annotation> annotations;
    while (at(K::At)) annotations.push_back(parse_annotation());
    StmtNode node = parse_statement_body();
    if (panic_) {
      synchronize();
      panic_ = false;
    }
    if (pos_ == start_pos) advance();  // always make progress
    return make_stmt(start, std::move(annotations), std::move(node));
  }

  StmtNode parse_statement_body() {
    switch (kind()) {
      case K::Semicolon:
        advance();
        return EmptyStmt{};
      case K::KwLet:
      case K::KwConst:
        return parse_let();
      case K::KwNote: {
        advance();
        NoteStmt n;
        n.pitch = parse_expr();
        n.duration = parse_expr();
        if (!at(K::Semicolon) && !at(K::RBrace) && !at(K::EndOfFile) && !panic_) n.lyric = parse_expr();
        expect(K::Semicolon, "';'");
        return n;
      }
      case K::KwRest: {
        advance();
        RestStmt r;
        r.duration = parse_expr();
        expect(K::Semicolon, "';'");
        return r;
      }
      case K::KwTempo: {
        advance();
        TempoStmt t;
        t.value = parse_expr();
        expect(K::Semicolon, "';'");
        return t;
      }
      case K::KwMeter: {
        advance();
        MeterStmt m;
        m.value = parse_expr();
        expect(K::Semicolon, "';'");
        return m;
      }
      case K::KwTrack:
      case K::KwPart:
      case K::KwSection: {
        ContainerDecl c;
        c.kind = at(K::KwTrack) ? ContainerDecl::Kind::Track
                 : at(K::KwPart) ? ContainerDecl::Kind::Part
                                 : ContainerDecl::Kind::Section;
        advance();
        parse_name(c.name, c.name_span, "a name");
        c.body = panic_ ? Block{} : parse_block();
        return c;
      }
      case K::KwFn:
      case K::KwPattern:
        return parse_fn();
      case K::KwIf:
        return parse_if();
      case K::KwFor: {
        advance();
        ForStmt f;
        parse_name(f.var, f.var_span, "a loop variable name");
        expect(K::KwIn, "'in'");
        f.iterable = panic_ ? nullptr : parse_expr();
        f.body = panic_ ? Block{} : parse_block();
        return f;
      }
      case K::KwWhile: {
        advance();
        WhileStmt w;
        w.cond = parse_expr();
        w.body = panic_ ? Block{} : parse_block();
        return w;
      }
      case K::KwReturn: {
        advance();
        ReturnStmt r;
        if (!at(K::Semicolon) && !at(K::RBrace) && !at(K::EndOfFile)) r.value = parse_expr();
        expect(K::Semicolon, "';'");
        return r;
      }
      case K::KwBreak:
        advance();
        expect(K::Semicolon, "';'");
        return BreakStmt{};
      case K::KwContinue:
        advance();
        expect(K::Semicolon, "';'");
        return ContinueStmt{};
      case K::LBrace: {
        BlockStmt b;
        b.block = parse_block();
        return b;
      }
      default:
        break;
    }
    if (is_reserved(kind())) {
      report("parse.reserved-keyword", describe() + " is reserved for a future version of the language");
      advance();
      return ErrorStmt{};
    }
    return parse_expression_statement();
  }

  void parse_name(std::string& out, Span& span, const char* what) {
    if (at(K::Identifier)) {
      out = text();
      span = cur_span();
      advance();
    } else {
      report("parse.expected-identifier", std::string("expected ") + what + ", found " + describe());
    }
  }

  StmtNode parse_let() {
    LetStmt let;
    let.is_const = at(K::KwConst);
    advance();
    parse_name(let.name, let.name_span, "a name");
    if (!panic_ && accept(K::Colon)) let.type = parse_type();
    if (expect(K::Eq, "'='")) let.init = parse_expr();
    expect(K::Semicolon, "';'");
    return let;
  }

  StmtNode parse_fn() {
    FnDecl fn;
    fn.is_pattern = at(K::KwPattern);
    advance();
    parse_name(fn.name, fn.name_span, "a name");
    if (!panic_ && expect(K::LParen, "'('")) {
      while (!at(K::RParen) && !at(K::EndOfFile) && !panic_) {
        Param p;
        p.id = id();
        const Span pstart = cur_span();
        parse_name(p.name, p.span, "a parameter name");
        if (!panic_ && accept(K::Colon)) p.type = parse_type();
        p.span = span_from(pstart);
        fn.params.push_back(std::move(p));
        if (!accept(K::Comma)) break;
      }
      expect(K::RParen, "')'");
    }
    if (!panic_ && accept(K::Arrow)) fn.return_type = parse_type();
    fn.body = panic_ ? Block{} : parse_block();
    return fn;
  }

  StmtNode parse_if() {
    advance();  // 'if'
    IfStmt s;
    s.cond = parse_expr();
    s.then_block = panic_ ? Block{} : parse_block();
    if (!panic_ && at(K::KwElse)) {
      advance();
      const Span start = cur_span();
      if (at(K::KwIf)) {
        s.else_branch = make_stmt(start, {}, parse_if());
      } else {
        BlockStmt b;
        b.block = parse_block();
        s.else_branch = make_stmt(start, {}, std::move(b));
      }
    }
    return s;
  }

  StmtNode parse_expression_statement() {
    ExprPtr lhs = parse_expr();
    if (is_assign_op(kind()) && !panic_) {
      const K op = kind();
      const bool valid = std::holds_alternative<NameExpr>(lhs->node) || std::holds_alternative<IndexExpr>(lhs->node) ||
                         std::holds_alternative<FieldExpr>(lhs->node);
      if (!valid) report_at(lhs->span, "parse.invalid-assignment-target", "cannot assign to this expression", false);
      advance();
      AssignStmt a;
      a.op = op;
      a.target = std::move(lhs);
      a.value = parse_expr();
      expect(K::Semicolon, "';'");
      return a;
    }
    expect(K::Semicolon, "';'");
    return ExprStmt{std::move(lhs)};
  }
};

}  // namespace

ParseResult parse(std::string_view source, const LexResult& lexed) { return Parser(source, lexed).run(); }

ParseResult parse(std::string_view source) { return parse(source, lex(source)); }

}  // namespace lvce::lang
