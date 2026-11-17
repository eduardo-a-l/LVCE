#include <catch2/catch_test_macros.hpp>

#include <string>
#include <vector>

#include <lvce/lang/parser.hpp>
#include <lvce/lang/sema.hpp>

using namespace lvce::lang;

namespace {

struct Out {
  ParseResult parsed;
  SemanticResult sema;
};

Out run(std::string_view src) {
  Out o;
  o.parsed = parse(src);
  INFO("source: " << src);
  REQUIRE_FALSE(o.parsed.has_errors());
  o.sema = analyze(o.parsed.program);
  return o;
}

std::vector<std::string> codes(std::string_view src) {
  std::vector<std::string> v;
  for (const auto& d : run(src).sema.diagnostics) v.push_back(d.code);
  return v;
}

using V = std::vector<std::string>;

// Wraps statements so they sit inside a part (where notes and rests are allowed).
std::string in_part(std::string_view body) { return "track t { part p { " + std::string(body) + " } }"; }

// The type of the initializer of the last top-level `let`.
std::string type_of_last_let(std::string_view src) {
  const auto o = run(src);
  REQUIRE(o.sema.diagnostics.empty());
  const auto& let = std::get<LetStmt>(o.parsed.program.stmts.back()->node);
  return to_string(o.sema.info.expr_types.at(let.init->id.value));
}

}  // namespace

TEST_CASE("sema: valid programs produce no diagnostics", "[lang][sema]") {
  CHECK(codes("").empty());
  CHECK(codes("let x = 1; let y = x + 2;").empty());
  CHECK(codes("tempo 120; meter 4/4; track v { part p { note C4 1/4 \"あ\"; rest 1/8; } }").empty());
  CHECK(codes(R"(
const lyric = "あ";
const root = C4;
pattern phrase(base: note, len: ratio) {
  for i in 0..4 {
    note base + i 1/4 lyric;
    rest len;
  }
}
fn double(x: int) -> int { return x * 2; }
track vocal {
  voice("TETO");
  part verse {
    phrase(root, 1/8);
    note double(60) 1/4;
    if true { rest 1; } else { rest 2; }
  }
}
)").empty());
}

TEST_CASE("sema: expression types", "[lang][sema]") {
  CHECK(type_of_last_let("let x = 1;") == "int");
  CHECK(type_of_last_let("let x = 1.5;") == "float");
  CHECK(type_of_last_let("let x = \"a\";") == "string");
  CHECK(type_of_last_let("let x = true;") == "bool");
  CHECK(type_of_last_let("let x = C4;") == "note");
  CHECK(type_of_last_let("let x = [1, 2];") == "[int]");
  CHECK(type_of_last_let("let x = [[1], [2]];") == "[[int]]");
  CHECK(type_of_last_let("let x = 0..4;") == "range");
  SECTION("division is exact") {
    CHECK(type_of_last_let("let x = 1/4;") == "ratio");
    CHECK(type_of_last_let("let x = 1/4 + 1;") == "ratio");
    CHECK(type_of_last_let("let x = 1/4 * 2;") == "ratio");
    CHECK(type_of_last_let("let x = 1.0 / 4;") == "float");
    CHECK(type_of_last_let("let x = 7 % 3;") == "int");
    CHECK(type_of_last_let("let x = 2 ** 3;") == "int");
    CHECK(type_of_last_let("let x = 1/2 ** 2;") == "ratio");
    CHECK(type_of_last_let("let x = 2.0 ** 2;") == "float");
  }
  SECTION("numeric promotion") {
    CHECK(type_of_last_let("let x = 1 + 2.5;") == "float");
    CHECK(type_of_last_let("let x = [1, 2.5];") == "[float]");
    CHECK(type_of_last_let("let x = -(1/4);") == "ratio");
  }
  SECTION("pitch arithmetic") {
    CHECK(type_of_last_let("let x = C4 + 2;") == "note");
    CHECK(type_of_last_let("let x = 2 + C4;") == "note");
    CHECK(type_of_last_let("let x = C4 - 2;") == "note");
    CHECK(type_of_last_let("let x = E4 - C4;") == "int");
  }
  SECTION("comparisons and logic") {
    CHECK(type_of_last_let("let x = 1 < 2;") == "bool");
    CHECK(type_of_last_let("let x = C4 < E4;") == "bool");
    CHECK(type_of_last_let("let x = 1 == 1.0;") == "bool");
    CHECK(type_of_last_let("let x = !true && false || true;") == "bool");
    CHECK(type_of_last_let("let x = \"a\" + \"b\";") == "string");
  }
  SECTION("indexing and len") {
    CHECK(type_of_last_let("let xs = [1, 2]; let x = xs[0];") == "int");
    CHECK(type_of_last_let("let xs = [1, 2]; let x = len(xs);") == "int");
    CHECK(type_of_last_let("let x = len(\"abc\");") == "int");
  }
  SECTION("annotation drives the type of an empty list") {
    CHECK(codes("let xs: [int] = [];").empty());
    CHECK(codes("let xs: [float] = [1, 2];").empty());
  }
}

TEST_CASE("sema: operator and type errors", "[lang][sema]") {
  CHECK(codes("let x = 1 + \"a\";") == V{"sema.invalid-operands"});
  CHECK(codes("let x = true + 1;") == V{"sema.invalid-operands"});
  CHECK(codes("let x = C4 + C4;") == V{"sema.invalid-operands"});
  CHECK(codes("let x = 1/2 % 2;") == V{"sema.invalid-operands"});
  CHECK(codes("let x = 2 ** 1/2;") == V{});  // (2 ** 1) / 2
  CHECK(codes("let x = 1 && true;") == V{"sema.invalid-operands"});
  CHECK(codes("let x = 1 == \"a\";") == V{"sema.invalid-operands"});
  CHECK(codes("let x = -\"a\";") == V{"sema.type-mismatch"});
  CHECK(codes("let x = !1;") == V{"sema.type-mismatch"});
  CHECK(codes("let x: int = 1.5;") == V{"sema.type-mismatch"});
  CHECK(codes("let x: float = 1;").empty());
  CHECK(codes("let x: ratio = 1;").empty());
  CHECK(codes("let x: int = 1/2;") == V{"sema.type-mismatch"});
  CHECK(codes("let x: note = 60;") == V{"sema.type-mismatch"});  // ints are accepted by `note`, not by `let`
  CHECK(codes("let x: [int] = [1.5];") == V{"sema.type-mismatch"});
  CHECK(codes("let x = [1, \"a\"];") == V{"sema.mixed-list"});
  CHECK(codes("let x = [];") == V{"sema.cannot-infer-list-type"});
  CHECK(codes("let x: wat = 1;") == V{"sema.unknown-type"});
  CHECK(codes("let n = 1; let x = n[0];") == V{"sema.not-indexable"});
  CHECK(codes("let xs = [1]; let y = xs[\"a\"];") == V{"sema.type-mismatch"});
  CHECK(codes("let x = 1; let y = x.foo;") == V{"sema.no-such-field"});
  CHECK(codes("let x = 1.5..3;") == V{"sema.type-mismatch"});
}

TEST_CASE("sema: errors do not cascade through unknown types", "[lang][sema]") {
  CHECK(codes("let x = nope + 1;") == V{"sema.undefined-name"});
  CHECK(codes("let x = nope + 1; let y = x * 2;") == V{"sema.undefined-name"});
  CHECK(codes("let x = nope; note x 1/4;").size() >= 1);
  CHECK(codes("let x: wat = 1; let y = x + 1;") == V{"sema.unknown-type"});
}

TEST_CASE("sema: names and scopes", "[lang][sema]") {
  CHECK(codes("let x = 1; let x = 2;") == V{"sema.redeclared"});
  CHECK(codes("let x = y;") == V{"sema.undefined-name"});
  CHECK(codes("let x = x;") == V{"sema.undefined-name"});     // not visible in its own initializer
  CHECK(codes("let y = x; let x = 1;") == V{"sema.undefined-name"});  // no use before declaration
  CHECK(codes("let x = 1; if true { let x = 2; }").empty());   // shadowing in an inner scope is fine
  CHECK(codes("if true { let a = 1; } let b = a;") == V{"sema.undefined-name"});
  CHECK(codes("for i in 0..3 { } let j = i;") == V{"sema.undefined-name"});
  CHECK(codes("let a = qq::r;") == V{"sema.unknown-path"});

  SECTION("suggestions for near misses") {
    const auto o = run("let tempoValue = 1; let x = tempoValu;");
    REQUIRE(o.sema.diagnostics.size() == 1);
    CHECK(o.sema.diagnostics[0].message.find("did you mean 'tempoValue'") != std::string::npos);
    const auto far = run("let x = zzzzzz;");
    CHECK(far.sema.diagnostics[0].message.find("did you mean") == std::string::npos);
  }
  SECTION("name bindings are recorded") {
    const auto o = run("let x = 1; let y = x;");
    const auto& let = std::get<LetStmt>(o.parsed.program.stmts[1]->node);
    const auto it = o.sema.info.bindings.find(let.init->id.value);
    REQUIRE(it != o.sema.info.bindings.end());
    CHECK(o.sema.info.symbols[it->second].name == "x");
    CHECK(o.sema.info.symbols[it->second].span.offset == 4);
  }
}

TEST_CASE("sema: constants", "[lang][sema]") {
  CHECK(codes("const a = 1; const b = a + 2; const c = [a, b]; const d = C4 + b;").empty());
  CHECK(codes("let v = 1; const a = v;") == V{"sema.const-not-constant"});
  CHECK(codes("fn f() -> int { return 1; } const a = f();") == V{"sema.const-not-constant"});
  CHECK(codes("const a = 1; a = 2;") == V{"sema.assign-to-immutable"});
  CHECK(codes("const a = [1]; a[0] = 2;") == V{"sema.assign-to-immutable"});
}

TEST_CASE("sema: assignment", "[lang][sema]") {
  CHECK(codes("let x = 1; x = 2; x += 3; x -= 1; x *= 2; x %= 5;").empty());
  CHECK(codes("let x = 1; x /= 2;") == V{"sema.type-mismatch"});  // int / int is a ratio, which is not an int
  CHECK(codes("let r = 1/2; r /= 2; r += 1;").empty());
  CHECK(codes("let x = 1; x = 1.5;") == V{"sema.type-mismatch"});
  CHECK(codes("let f = 1.0; f = 2;").empty());
  CHECK(codes("let xs = [1, 2]; xs[0] = 5;").empty());
  CHECK(codes("let xs = [1, 2]; xs[0] = \"a\";") == V{"sema.type-mismatch"});
  CHECK(codes("let x = 1; x += \"a\";") == V{"sema.invalid-operands"});
  CHECK(codes("fn f(a: int) { a = 2; }") == V{"sema.assign-to-immutable"});
  CHECK(codes("for i in 0..3 { i = 1; }") == V{"sema.assign-to-immutable"});
  CHECK(codes("nope = 1;") == V{"sema.undefined-name"});
}

TEST_CASE("sema: calls", "[lang][sema]") {
  const std::string decl = "fn add(a: int, b: float) -> float { return a + b; } ";
  CHECK(codes(decl + "let x = add(1, 2.5);").empty());
  CHECK(codes(decl + "let x = add(1, 2);").empty());  // int widens to float
  CHECK(codes(decl + "let x = add(1);") == V{"sema.wrong-arity"});
  CHECK(codes(decl + "let x = add(1, 2, 3);") == V{"sema.wrong-arity"});
  CHECK(codes(decl + "let x = add(\"a\", 2.5);") == V{"sema.type-mismatch"});
  CHECK(codes(decl + "let x = add;") == V{"sema.function-as-value"});
  CHECK(codes("let v = 1; let x = v(2);") == V{"sema.not-callable"});
  CHECK(codes("let x = nope(1);") == V{"sema.undefined-name"});
  CHECK(codes("let f = 1; let x = (f)(2);") == V{"sema.not-callable"});
  CHECK(type_of_last_let(decl + "let x = add(1, 2.5);") == "float");
  CHECK(codes("let x = len(1);") == V{"sema.type-mismatch"});
  CHECK(codes("let x = len();") == V{"sema.wrong-arity"});
  CHECK(codes("voice(\"TETO\");").empty());
  CHECK(codes("voice(1);") == V{"sema.type-mismatch"});
  CHECK(codes("fn p(xs: [int]) {} p([]);").empty());  // the parameter type types the empty list

  SECTION("functions can be used before their declaration") {
    CHECK(codes("let x = later(1); fn later(a: int) -> int { return a; }").empty());
    CHECK(codes("fn a() -> int { return b(); } fn b() -> int { return a(); }").empty());
  }
  SECTION("duplicates and missing annotations") {
    CHECK(codes("fn f() {} fn f() {}") == V{"sema.redeclared"});
    CHECK(codes("fn f(a, b: int) {}") == V{"sema.missing-param-type"});
    CHECK(codes("fn f(a: int, a: int) {}") == V{"sema.redeclared"});
    CHECK(codes("fn f(a: wat) {}") == V{"sema.unknown-type"});
  }
  SECTION("a call that returns nothing has no value") {
    CHECK(codes("fn f() {} let x = f();") == V{"sema.void-value"});
    CHECK(codes("fn f() {} fn g(a: int) {} g(f());") == V{"sema.void-value"});
    CHECK(codes("fn f() {} f();").empty());
  }
}

TEST_CASE("sema: functions and returns", "[lang][sema]") {
  CHECK(codes("fn f() -> int { return 1; }").empty());
  CHECK(codes("fn f() -> int { if true { return 1; } else { return 2; } }").empty());
  CHECK(codes("fn f() -> int { }") == V{"sema.missing-return"});
  CHECK(codes("fn f() -> int { if true { return 1; } }") == V{"sema.missing-return"});
  CHECK(codes("fn f() -> int { while true { return 1; } }") == V{"sema.missing-return"});
  CHECK(codes("fn f() -> int { return 1.5; }") == V{"sema.type-mismatch"});
  CHECK(codes("fn f() -> float { return 1; }").empty());
  CHECK(codes("fn f() -> int { return; }") == V{"sema.missing-return-value"});  // reported once, not twice
  CHECK(codes("fn f() { return 1; }") == V{"sema.return-without-type"});
  CHECK(codes("fn f() { return; }").empty());
  CHECK(codes("return 1;") == V{"sema.misplaced-return"});
  CHECK(codes("fn f() -> wat { }") == V{"sema.unknown-type"});

  SECTION("patterns") {
    CHECK(codes("pattern p() { return; }").empty());
    CHECK(codes("pattern p() { return 1; }") == V{"sema.return-value-in-pattern"});
    CHECK(codes("pattern p() -> int { }") == V{"sema.pattern-return-type"});
  }
  SECTION("declarations only at top level") {
    CHECK(codes("track t { fn f() {} }") == V{"sema.misplaced-declaration"});
    CHECK(codes("if true { pattern p() {} }") == V{"sema.misplaced-declaration"});
  }
}

TEST_CASE("sema: control flow", "[lang][sema]") {
  CHECK(codes("if 1 { }") == V{"sema.type-mismatch"});
  CHECK(codes("while \"a\" { break; }") == V{"sema.type-mismatch"});
  CHECK(codes("for i in 0..3 { let j = i + 1; }").empty());
  CHECK(codes("for x in [1, 2] { let y: int = x; }").empty());
  CHECK(codes("for x in 5 { }") == V{"sema.not-iterable"});
  CHECK(codes("for x in [1.5] { let y: int = x; }") == V{"sema.type-mismatch"});
  CHECK(codes("break;") == V{"sema.misplaced-break"});
  CHECK(codes("continue;") == V{"sema.misplaced-continue"});
  CHECK(codes("while true { if true { break; } continue; }").empty());
  CHECK(codes("while true { fn_decl_free(); }") == V{"sema.undefined-name"});
  CHECK(codes("fn f() { break; }") == V{"sema.misplaced-break"});
}

TEST_CASE("sema: unreachable code and unused expressions are warnings", "[lang][sema]") {
  const auto o = run("fn f() -> int { return 1; let x = 2; let y = 3; }");
  REQUIRE(o.sema.diagnostics.size() == 1);  // reported once per block
  CHECK(o.sema.diagnostics[0].code == "sema.unreachable-code");
  CHECK(o.sema.diagnostics[0].severity == Severity::Warning);
  CHECK_FALSE(o.sema.has_errors());
  CHECK(codes("while true { break; let x = 1; }") == V{"sema.unreachable-code"});
  CHECK(codes("fn f() -> int { if true { return 1; } else { return 2; } let x = 1; }") == V{"sema.unreachable-code"});
  CHECK(codes("1 + 2;") == V{"sema.unused-expression"});
  CHECK(codes("let x = 1; x;") == V{"sema.unused-expression"});
}

TEST_CASE("sema: where statements may appear", "[lang][sema]") {
  CHECK(codes("note C4 1/4;") == V{"sema.misplaced-event"});
  CHECK(codes("rest 1;") == V{"sema.misplaced-event"});
  CHECK(codes("track t { note C4 1/4; }") == V{"sema.misplaced-event"});
  CHECK(codes("fn f() { note C4 1/4; }") == V{"sema.misplaced-event"});
  CHECK(codes("pattern p() { note C4 1/4; rest 1; }").empty());
  CHECK(codes(in_part("note C4 1/4; rest 1;")).empty());
  CHECK(codes(in_part("if true { note C4 1/4; } for i in 0..2 { rest 1; }")).empty());

  CHECK(codes("track t { track u { } }") == V{"sema.misplaced-container"});
  CHECK(codes("part p { }") == V{"sema.misplaced-container"});
  CHECK(codes("section s { }") == V{"sema.misplaced-container"});
  CHECK(codes("track t { part p { part q { } } }") == V{"sema.misplaced-container"});
  CHECK(codes("track t { section s { part p { } section u { part q { } } } }").empty());
  CHECK(codes("track t { part a { } part a { } }") == V{"sema.duplicate-name"});
  CHECK(codes("track t { part a { } } track t { }") == V{"sema.duplicate-name"});
  CHECK(codes("track t { part a { } section a { } }") == V{"sema.duplicate-name"});
  CHECK(codes("track t { part a { } } track u { part a { } }").empty());

  CHECK(codes("tempo 100; track t { tempo 90; part p { tempo 80; } }").empty());
  CHECK(codes("pattern p() { tempo 100; }") == V{"sema.misplaced-tempo"});
  CHECK(codes("fn f() { meter 3/4; }") == V{"sema.misplaced-meter"});

  SECTION("calling a pattern needs an event context") {
    CHECK(codes("pattern q() { rest 1; } q();") == V{"sema.misplaced-event"});
    CHECK(codes("pattern q() { rest 1; } track t { q(); }") == V{"sema.misplaced-event"});
    CHECK(codes("pattern q() { rest 1; } pattern r() { q(); }").empty());
    CHECK(codes("pattern q() { rest 1; } fn f() { q(); }") == V{"sema.misplaced-event"});
  }
}

TEST_CASE("sema: musical validation", "[lang][sema]") {
  SECTION("durations") {
    CHECK(codes(in_part("note C4 0;")) == V{"sema.invalid-duration"});
    CHECK(codes(in_part("note C4 (-1/4);")) == V{"sema.invalid-duration"});
    CHECK(codes(in_part("rest 0;")) == V{"sema.invalid-duration"});
    CHECK(codes(in_part("rest 1 - 1;")) == V{"sema.invalid-duration"});
    CHECK(codes(in_part("note C4 1/4 + 1/4;")).empty());
    CHECK(codes(in_part("note C4 3;")).empty());
    CHECK(codes(in_part("note C4 0.25;")) == V{"sema.type-mismatch"});
    CHECK(codes(in_part("note C4 \"x\";")) == V{"sema.type-mismatch"});
    CHECK(codes(in_part("let d = 1/4; note C4 d;")).empty());
    CHECK(codes(in_part("let d = 0; note C4 d;")).empty());  // a variable's value is not known statically
    CHECK(codes("const d = 0; track t { part p { note C4 d; } }") == V{"sema.invalid-duration"});
    CHECK(codes(in_part("note C4 1/0;")) == V{"sema.division-by-zero"});
  }
  SECTION("pitches") {
    CHECK(codes(in_part("note 60 1/4;")).empty());
    CHECK(codes(in_part("note 128 1/4;")) == V{"sema.pitch-out-of-range"});
    CHECK(codes(in_part("note -1 1/4;")) == V{"sema.pitch-out-of-range"});
    CHECK(codes(in_part("note C4 + 100 1/4;")) == V{"sema.pitch-out-of-range"});
    CHECK(codes(in_part("note G9 1/4;")).empty());
    CHECK(codes(in_part("note G9 + 1 1/4;")) == V{"sema.pitch-out-of-range"});
    CHECK(codes(in_part("note 60.5 1/4;")) == V{"sema.type-mismatch"});
    CHECK(codes(in_part("note \"C4\" 1/4;")) == V{"sema.type-mismatch"});
    CHECK(codes(in_part("note C4 1/4 5;")) == V{"sema.type-mismatch"});
    CHECK(codes(in_part("for i in 0..200 { note i 1/4; }")).empty());  // not constant, checked at evaluation
    CHECK(codes("const root = C4; track t { part p { note root + 70 1/4; } }") == V{"sema.pitch-out-of-range"});
  }
  SECTION("tempo") {
    CHECK(codes("tempo 120;").empty());
    CHECK(codes("tempo 90.5;").empty());
    CHECK(codes("tempo 0;") == V{"sema.invalid-tempo"});
    CHECK(codes("tempo -5;") == V{"sema.invalid-tempo"});
    CHECK(codes("tempo 1001;") == V{"sema.invalid-tempo"});
    CHECK(codes("tempo 1000;").empty());
    CHECK(codes("tempo \"fast\";") == V{"sema.type-mismatch"});
    CHECK(codes("tempo 480/4;").empty());
  }
  SECTION("meter is read literally") {
    CHECK(codes("meter 4/4; meter 3/4; meter 6/8; meter 7/8; meter 12/8; meter 5/4; meter 1/1;").empty());
    CHECK(codes("meter 0/4;") == V{"sema.invalid-meter"});
    CHECK(codes("meter 4/3;") == V{"sema.invalid-meter"});
    CHECK(codes("meter 4/0;").size() >= 1);
    CHECK(codes("meter 65/4;") == V{"sema.invalid-meter"});
    CHECK(codes("meter 4/128;") == V{"sema.invalid-meter"});
    CHECK(codes("meter 4;") == V{"sema.invalid-meter"});
    CHECK(codes("meter 2 + 2/4;") == V{"sema.invalid-meter"});
    CHECK(codes("let n = 3; meter n/4;") == V{"sema.invalid-meter"});
  }
}

TEST_CASE("sema: constant folding is exact", "[lang][sema]") {
  // 1/4 + 1/4 + 1/2 is exactly 1, so this is a whole-note rest, not a 0.9999 one.
  CHECK(codes(in_part("rest 1/4 + 1/4 - 1/2;")) == V{"sema.invalid-duration"});
  CHECK(codes(in_part("rest 1/3 + 1/3 + 1/3 - 1;")) == V{"sema.invalid-duration"});
  CHECK(codes(in_part("rest 1/3 + 1/3 + 1/3;")).empty());
  CHECK(codes(in_part("rest (1/2) ** -1 - 2;")) == V{"sema.invalid-duration"});
  CHECK(codes(in_part("rest 2 ** 62;")).empty());
  SECTION("overflow folds to unknown instead of a wrong value") {
    CHECK(codes(in_part("rest 2 ** 63 * 0 + 1 - 1;")).empty());  // not provably zero, so no false error
    CHECK(codes(in_part("rest 9223372036854775807 + 1;")).empty());
  }
  SECTION("multiplication overflow is detected in every sign combination") {
    const std::string big = "4611686018427387904";  // 2^62
    CHECK(codes("let x = " + big + " * 2 / 0;") == V{"sema.division-by-zero"});  // folds to unknown, rhs is still checked
    CHECK(codes(in_part("rest " + big + " * 4 - " + big + " * 4;")).empty());
    CHECK(codes(in_part("rest -" + big + " * 4;")).empty());
    CHECK(codes(in_part("rest (-" + big + ") * (-4);")).empty());
    CHECK(codes(in_part("rest (-" + big + ") * 4;")).empty());
    CHECK(codes(in_part("rest 3037000500 * 3037000500;")).empty());  // just over 2^63
    CHECK(codes(in_part("rest 3037000499 * 3037000499 - 1;")).empty());
    CHECK(codes(in_part("rest 1/4611686018427387904 * 1/4611686018427387904;")).empty());
  }
  SECTION("negative integer exponent") {
    CHECK(codes("let x = 2 ** -1;") == V{"sema.negative-exponent"});
    CHECK(codes("let x = 2.0 ** -1;").empty());
    CHECK(codes("let x = (1/2) ** -1;").empty());
    CHECK(codes("let x = 1/2 ** -1;") == V{"sema.negative-exponent"});  // that is 1 / (2 ** -1)
  }
  SECTION("division by zero") {
    CHECK(codes("let x = 1 / 0;") == V{"sema.division-by-zero"});
    CHECK(codes("let x = 1 % 0;") == V{"sema.division-by-zero"});
    CHECK(codes("let x = 1.5 / 0.0;") == V{"sema.division-by-zero"});
    CHECK(codes("let x = 1 / (2 - 2);") == V{"sema.division-by-zero"});
    CHECK(codes("let z = 0; let x = 1 / z;").empty());  // unknown statically
  }
}

TEST_CASE("sema: annotations", "[lang][sema]") {
  CHECK(codes("track t { part p { @id(\"n1\") note C4 1/4; @id(\"n2\") rest 1; } }").empty());
  CHECK(codes("@id(\"t\") track t { }").empty());
  CHECK(codes("track t { part p { @id(\"a\") note C4 1/4; @id(\"a\") rest 1; } }") == V{"sema.duplicate-id"});
  CHECK(codes("track t { part p { @id note C4 1/4; } }") == V{"sema.invalid-annotation"});
  CHECK(codes("track t { part p { @id(1) note C4 1/4; } }") == V{"sema.invalid-annotation"});
  CHECK(codes("track t { part p { @id(\"a\", \"b\") note C4 1/4; } }") == V{"sema.invalid-annotation"});
  CHECK(codes("track t { part p { @id(\"\") note C4 1/4; } }") == V{"sema.invalid-annotation"});
  CHECK(codes("track t { part p { @id(\"~x\") note C4 1/4; } }") == V{"sema.invalid-annotation"});  // '~' is reserved
  CHECK(codes("@id(\"x\") let a = 1;") == V{"sema.misplaced-annotation"});
  CHECK(codes("track t { part p { @color(\"red\") note C4 1/4; } }") == V{"sema.unknown-annotation"});

  SECTION("an id in code that runs several times is only a warning") {
    const auto o = run("track t { part p { for i in 0..4 { @id(\"n\") note C4 1/4; } } }");
    REQUIRE(o.sema.diagnostics.size() == 1);
    CHECK(o.sema.diagnostics[0].code == "sema.id-in-repeated-context");
    CHECK(o.sema.diagnostics[0].severity == Severity::Warning);
    CHECK(codes("pattern p() { @id(\"n\") rest 1; }") == V{"sema.id-in-repeated-context"});
  }
}

TEST_CASE("sema: syntax-error trees are analyzed quietly", "[lang][sema]") {
  const auto p = parse("let x = ; let y = x + 1; track { rest 1; } note C4 1/4;");
  REQUIRE(p.has_errors());
  const auto s = analyze(p.program);
  // Error nodes add no diagnostics of their own; only real semantic problems (here, the misplaced note).
  for (const auto& d : s.diagnostics) CHECK(d.code != "sema.type-mismatch");
  bool misplaced = false;
  for (const auto& d : s.diagnostics) misplaced = misplaced || d.code == "sema.misplaced-event";
  CHECK(misplaced);
}

TEST_CASE("sema: Type", "[lang][sema]") {
  CHECK(to_string(Type::list(Type::list(Type::of(Type::Kind::Int)))) == "[[int]]");
  CHECK(Type::list(Type::of(Type::Kind::Int)) == Type::list(Type::of(Type::Kind::Int)));
  CHECK_FALSE(Type::list(Type::of(Type::Kind::Int)) == Type::list(Type::of(Type::Kind::Float)));
  CHECK_FALSE(Type::list(Type::of(Type::Kind::Int)) == Type::of(Type::Kind::Int));
  CHECK(Type::of(Type::Kind::Ratio).is_numeric());
  CHECK_FALSE(Type::of(Type::Kind::Note).is_numeric());
}

TEST_CASE("sema: never crashes on arbitrary token soup", "[lang][sema]") {
  std::uint64_t state = 0xDEADBEEFCAFEF00DULL;
  auto next = [&] {
    state = state * 6364136223846793005ULL + 1442695040888963407ULL;
    return static_cast<std::uint32_t>(state >> 33);
  };
  const std::vector<std::string> pieces = {
      "let ", "const ", "fn ", "pattern ", "track ", "part ", "section ", "tempo ", "meter ", "note ", "rest ", "if ",
      "else ", "for ", "in ", "while ", "return ", "break ", "continue ", "x ", "y ", "f ", "C4 ", "1 ", "2.5 ", "0 ",
      "\"s\" ", "+ ", "- ", "* ", "/ ", "% ", "** ", "= ", "== ", "+= ", ".. ", ". ", ", ", "; ", ": ", "-> ", "( ",
      ") ", "{ ", "} ", "[ ", "] ", "@id ", "@id(\"a\") ", "int ", "[int] ", "true ", "&& ", "< ", "! "};
  for (int round = 0; round < 3000; ++round) {
    std::string src;
    const auto n = next() % 50;
    for (std::uint32_t i = 0; i < n; ++i) src += pieces[next() % pieces.size()];
    INFO("round " << round << ": " << src);
    const auto p = parse(src);
    const auto s = analyze(p.program);
    for (const auto& d : s.diagnostics) {
      CHECK(d.span.end() <= src.size());
      CHECK_FALSE(d.code.empty());
    }
  }
}
