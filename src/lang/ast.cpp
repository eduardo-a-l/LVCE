#include <lvce/lang/ast.hpp>

#include <sstream>

#include <lvce/core/note_name.hpp>

namespace lvce::lang {
namespace {

std::string op_text(TokenKind k) {
  std::string s(to_string(k));
  return s.size() >= 2 ? s.substr(1, s.size() - 2) : s;  // strip the quotes
}

std::string quoted(const std::string& v) {
  std::string out = "\"";
  for (const char c : v) {
    if (c == '"' || c == '\\') {
      out += '\\';
      out += c;
    } else if (c == '\n') {
      out += "\\n";
    } else {
      out += c;
    }
  }
  return out + "\"";
}

std::string join(const std::vector<std::string>& path) {
  std::string out;
  for (const auto& p : path) out += (out.empty() ? "" : "::") + p;
  return out;
}

struct Printer {
  std::ostringstream out;

  void type(const TypeExpr* t) {
    if (!t) return;
    out << ' ';
    if (t->element) {
      out << '[';
      type_inner(*t->element);
      out << ']';
    } else {
      out << join(t->path);
    }
  }
  void type_inner(const TypeExpr& t) {
    if (t.element) {
      out << '[';
      type_inner(*t.element);
      out << ']';
    } else {
      out << join(t.path);
    }
  }

  void expr(const Expr& e) {
    std::visit(
        [&](const auto& n) {
          using T = std::decay_t<decltype(n)>;
          if constexpr (std::is_same_v<T, IntLit>) out << n.value;
          else if constexpr (std::is_same_v<T, FloatLit>) out << n.value << 'f';
          else if constexpr (std::is_same_v<T, StringLit>) out << quoted(n.value);
          else if constexpr (std::is_same_v<T, NoteLit>) out << core::note_name(n.midi);
          else if constexpr (std::is_same_v<T, BoolLit>) out << (n.value ? "true" : "false");
          else if constexpr (std::is_same_v<T, NameExpr>) out << join(n.path);
          else if constexpr (std::is_same_v<T, ListLit>) {
            out << "(list";
            for (const auto& x : n.elements) { out << ' '; expr(*x); }
            out << ')';
          } else if constexpr (std::is_same_v<T, UnaryExpr>) {
            out << '(' << op_text(n.op) << ' ';
            expr(*n.operand);
            out << ')';
          } else if constexpr (std::is_same_v<T, BinaryExpr>) {
            out << '(' << op_text(n.op) << ' ';
            expr(*n.lhs);
            out << ' ';
            expr(*n.rhs);
            out << ')';
          } else if constexpr (std::is_same_v<T, RangeExpr>) {
            out << '(' << (n.inclusive ? "..=" : "..") << ' ';
            expr(*n.lo);
            out << ' ';
            expr(*n.hi);
            out << ')';
          } else if constexpr (std::is_same_v<T, CallExpr>) {
            out << "(call ";
            expr(*n.callee);
            for (const auto& x : n.args) { out << ' '; expr(*x); }
            out << ')';
          } else if constexpr (std::is_same_v<T, IndexExpr>) {
            out << "(index ";
            expr(*n.base);
            out << ' ';
            expr(*n.index);
            out << ')';
          } else if constexpr (std::is_same_v<T, FieldExpr>) {
            out << "(. ";
            expr(*n.base);
            out << ' ' << n.name << ')';
          } else {
            out << "<error>";
          }
        },
        e.node);
  }

  void opt(const ExprPtr& e) {
    if (!e) return;
    out << ' ';
    expr(*e);
  }

  void block(const Block& b) {
    out << "(block";
    for (const auto& s : b.stmts) { out << ' '; stmt(*s); }
    out << ')';
  }

  void stmt(const Stmt& s) {
    if (!s.annotations.empty()) {
      out << "(annotated";
      for (const auto& a : s.annotations) {
        out << " (@" << a.name;
        for (const auto& x : a.args) { out << ' '; expr(*x); }
        out << ')';
      }
      out << ' ';
    }
    std::visit(
        [&](const auto& n) {
          using T = std::decay_t<decltype(n)>;
          if constexpr (std::is_same_v<T, LetStmt>) {
            out << '(' << (n.is_const ? "const " : "let ") << n.name;
            type(n.type.get());
            opt(n.init);
            out << ')';
          } else if constexpr (std::is_same_v<T, AssignStmt>) {
            out << '(' << op_text(n.op) << ' ';
            expr(*n.target);
            opt(n.value);
            out << ')';
          } else if constexpr (std::is_same_v<T, ExprStmt>) {
            out << "(expr";
            opt(n.expr);
            out << ')';
          } else if constexpr (std::is_same_v<T, NoteStmt>) {
            out << "(note";
            opt(n.pitch);
            opt(n.duration);
            opt(n.lyric);
            out << ')';
          } else if constexpr (std::is_same_v<T, RestStmt>) {
            out << "(rest";
            opt(n.duration);
            out << ')';
          } else if constexpr (std::is_same_v<T, BlockStmt>) {
            block(n.block);
          } else if constexpr (std::is_same_v<T, IfStmt>) {
            out << "(if";
            opt(n.cond);
            out << ' ';
            block(n.then_block);
            if (n.else_branch) { out << ' '; stmt(*n.else_branch); }
            out << ')';
          } else if constexpr (std::is_same_v<T, ForStmt>) {
            out << "(for " << n.var;
            opt(n.iterable);
            out << ' ';
            block(n.body);
            out << ')';
          } else if constexpr (std::is_same_v<T, WhileStmt>) {
            out << "(while";
            opt(n.cond);
            out << ' ';
            block(n.body);
            out << ')';
          } else if constexpr (std::is_same_v<T, ReturnStmt>) {
            out << "(return";
            opt(n.value);
            out << ')';
          } else if constexpr (std::is_same_v<T, BreakStmt>) out << "(break)";
          else if constexpr (std::is_same_v<T, ContinueStmt>) out << "(continue)";
          else if constexpr (std::is_same_v<T, TempoStmt>) {
            out << "(tempo";
            opt(n.value);
            out << ')';
          } else if constexpr (std::is_same_v<T, MeterStmt>) {
            out << "(meter";
            opt(n.value);
            out << ')';
          } else if constexpr (std::is_same_v<T, ContainerDecl>) {
            out << '(' << (n.kind == ContainerDecl::Kind::Track ? "track" : n.kind == ContainerDecl::Kind::Part ? "part" : "section")
                << ' ' << n.name << ' ';
            block(n.body);
            out << ')';
          } else if constexpr (std::is_same_v<T, FnDecl>) {
            out << '(' << (n.is_pattern ? "pattern " : "fn ") << n.name << " (";
            bool first = true;
            for (const auto& p : n.params) {
              out << (first ? "" : " ") << p.name;
              if (p.type) { out << ':'; type_inner(*p.type); }
              first = false;
            }
            out << ')';
            if (n.return_type) { out << " ->"; type(n.return_type.get()); }
            out << ' ';
            block(n.body);
            out << ')';
          } else if constexpr (std::is_same_v<T, EmptyStmt>) out << "(empty)";
          else out << "<error>";
        },
        s.node);
    if (!s.annotations.empty()) out << ')';
  }
};

}  // namespace

std::string dump(const Program& program) {
  Printer p;
  p.out << "(program";
  for (const auto& s : program.stmts) { p.out << ' '; p.stmt(*s); }
  p.out << ')';
  return p.out.str();
}

std::string dump(const Expr& expr) {
  Printer p;
  p.expr(expr);
  return p.out.str();
}

}  // namespace lvce::lang
