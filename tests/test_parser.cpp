#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <set>
#include <string>
#include <vector>

#include <lvce/lang/parser.hpp>

using namespace lvce::lang;

namespace {

std::string d(std::string_view src) { return dump(parse(src).program); }

std::vector<std::string> codes(std::string_view src) {
  std::vector<std::string> out;
  for (const auto& dg : parse(src).diagnostics) out.push_back(dg.code);
  return out;
}

std::string wrap(std::string_view s) { return "(program " + std::string(s) + ")"; }

}  // namespace

TEST_CASE("parser: empty and trivial programs", "[lang][parser]") {
  CHECK(d("") == "(program)");
  CHECK(d("  // only a comment\n /* and another */ ") == "(program)");
  CHECK(d(";;") == wrap("(empty) (empty)"));
  CHECK_FALSE(parse("").has_errors());
}

TEST_CASE("parser: let and const", "[lang][parser]") {
  CHECK(d("let x = 1;") == wrap("(let x 1)"));
  CHECK(d("const y: int = 2;") == wrap("(const y int 2)"));
  CHECK(d("let l: [int] = [1, 2];") == wrap("(let l [int] (list 1 2))"));
  CHECK(d("let n: [[int]] = [];") == wrap("(let n [[int]] (list))"));
  CHECK(d("let m: a::B = c;") == wrap("(let m a::B c)"));
  CHECK(d("let ボーカル = \"あ\";") == wrap("(let ボーカル \"あ\")"));
}

TEST_CASE("parser: `note` is also a type name", "[lang][parser]") {
  CHECK(d("let p: note = C4;") == wrap("(let p note C4)"));
  CHECK(d("fn f(base: note, xs: [note]) -> note { return base; }") ==
        wrap("(fn f (base:note xs:[note]) -> note (block (return base)))"));
  CHECK(d("note C4 1/4;") == wrap("(note C4 (/ 1 4))"));  // the statement keyword still works
}

TEST_CASE("parser: literals", "[lang][parser]") {
  CHECK(d("let a = 1.5;") == wrap("(let a 1.5f)"));
  CHECK(d("let a = true;") == wrap("(let a true)"));
  CHECK(d("let a = false;") == wrap("(let a false)"));
  CHECK(d("let a = C#4;") == wrap("(let a C#4)"));
  CHECK(d("let a = \"x\\ny\";") == wrap("(let a \"x\\ny\")"));
}

TEST_CASE("parser: operator precedence and associativity", "[lang][parser]") {
  CHECK(d("let x = 1 + 2 * 3;") == wrap("(let x (+ 1 (* 2 3)))"));
  CHECK(d("let x = 1 - 2 - 3;") == wrap("(let x (- (- 1 2) 3))"));
  CHECK(d("let x = 8 / 4 / 2;") == wrap("(let x (/ (/ 8 4) 2))"));
  CHECK(d("let x = 2 ** 3 ** 2;") == wrap("(let x (** 2 (** 3 2)))"));
  CHECK(d("let x = -2 ** 2;") == wrap("(let x (- (** 2 2)))"));
  CHECK(d("let x = 2 ** -1;") == wrap("(let x (** 2 (- 1)))"));
  CHECK(d("let x = - - 1;") == wrap("(let x (- (- 1)))"));
  CHECK(d("let x = !a && b;") == wrap("(let x (&& (! a) b))"));
  CHECK(d("let x = a || b && c == d < e + f * g;") == wrap("(let x (|| a (&& b (== c (< d (+ e (* f g)))))))"));
  CHECK(d("let x = a != b == c;") == wrap("(let x (== (!= a b) c))"));
  CHECK(d("let x = (1 + 2) * 3;") == wrap("(let x (* (+ 1 2) 3))"));
  CHECK(d("let x = 7 % 3;") == wrap("(let x (% 7 3))"));
}

TEST_CASE("parser: ranges", "[lang][parser]") {
  CHECK(d("let r = 1..4;") == wrap("(let r (.. 1 4))"));
  CHECK(d("let r = 0..=n + 1;") == wrap("(let r (..= 0 (+ n 1)))"));
  CHECK(d("let r = a || b..c;") == wrap("(let r (.. (|| a b) c))"));
}

TEST_CASE("parser: postfix expressions", "[lang][parser]") {
  CHECK(d("f();") == wrap("(expr (call f))"));
  CHECK(d("f(1, 2,);") == wrap("(expr (call f 1 2))"));
  CHECK(d("a::b(1);") == wrap("(expr (call a::b 1))"));
  CHECK(d("a.b(1)[2];") == wrap("(expr (index (call (. a b) 1) 2))"));
  CHECK(d("a.b.c;") == wrap("(expr (. (. a b) c))"));
  CHECK(d("f(g(1), [2, 3]);") == wrap("(expr (call f (call g 1) (list 2 3)))"));
  CHECK(d("-a.b;") == wrap("(expr (- (. a b)))"));
}

TEST_CASE("parser: assignment", "[lang][parser]") {
  CHECK(d("x = 1; x += 2; x -= 3; x *= 4; x /= 5; x %= 6;") ==
        wrap("(= x 1) (+= x 2) (-= x 3) (*= x 4) (/= x 5) (%= x 6)"));
  CHECK(d("a[0] = 1; a.b = 2;") == wrap("(= (index a 0) 1) (= (. a b) 2)"));
  CHECK(codes("1 = 2;") == std::vector<std::string>{"parse.invalid-assignment-target"});
  CHECK(codes("f() = 2;") == std::vector<std::string>{"parse.invalid-assignment-target"});
  CHECK(codes("(a + b) = 2; rest 1;").size() == 1);
}

TEST_CASE("parser: musical statements", "[lang][parser]") {
  CHECK(d("tempo 120;") == wrap("(tempo 120)"));
  CHECK(d("tempo 90.5;") == wrap("(tempo 90.5f)"));
  CHECK(d("meter 4/4;") == wrap("(meter (/ 4 4))"));
  CHECK(d("note C4 1/4 \"あ\";") == wrap("(note C4 (/ 1 4) \"あ\")"));
  CHECK(d("note C4 1/4;") == wrap("(note C4 (/ 1 4))"));
  CHECK(d("note p 1/8 lyric;") == wrap("(note p (/ 1 8) lyric)"));
  CHECK(d("rest 1/8;") == wrap("(rest (/ 1 8))"));
  CHECK(d("note C4 d;") == wrap("(note C4 d)"));
  CHECK_FALSE(parse("note C4 1/4 \"あ\";").has_errors());
}

TEST_CASE("parser: annotations", "[lang][parser]") {
  CHECK(d("@id(\"n1\") note C4 1/4;") == wrap("(annotated (@id \"n1\") (note C4 (/ 1 4)))"));
  CHECK(d("@a @b(1, 2) rest 1;") == wrap("(annotated (@a) (@b 1 2) (rest 1))"));
  CHECK(d("@id(\"t\") track v { }") == wrap("(annotated (@id \"t\") (track v (block)))"));
  const auto r = parse("@id(\"n1\") rest 1;");
  REQUIRE(r.program.stmts.size() == 1);
  CHECK(r.program.stmts[0]->span.offset == 0);  // the statement span includes the annotation
  CHECK(r.program.stmts[0]->annotations.size() == 1);
  CHECK(codes("@ rest 1;") == std::vector<std::string>{"parse.expected-identifier"});
}

TEST_CASE("parser: containers", "[lang][parser]") {
  CHECK(d("track vocal { part verse { note C4 1/4; } }") ==
        wrap("(track vocal (block (part verse (block (note C4 (/ 1 4))))))"));
  CHECK(d("section chorus { }") == wrap("(section chorus (block))"));
  CHECK(d("track ボーカル { }") == wrap("(track ボーカル (block))"));
}

TEST_CASE("parser: functions and patterns", "[lang][parser]") {
  CHECK(d("fn add(a: int, b) -> int { return a + b; }") == wrap("(fn add (a:int b) -> int (block (return (+ a b))))"));
  CHECK(d("pattern chorus() { rest 1; }") == wrap("(pattern chorus () (block (rest 1)))"));
  CHECK(d("fn f(xs: [int],) { }") == wrap("(fn f (xs:[int]) (block))"));
  CHECK(d("fn f() -> [int] { return [1]; }") == wrap("(fn f () -> [int] (block (return (list 1))))"));
  CHECK(d("fn f() { return; }") == wrap("(fn f () (block (return)))"));
}

TEST_CASE("parser: control flow", "[lang][parser]") {
  CHECK(d("for i in 0..4 { note C4 1/4; }") == wrap("(for i (.. 0 4) (block (note C4 (/ 1 4))))"));
  CHECK(d("for x in xs { }") == wrap("(for x xs (block))"));
  CHECK(d("if a { x = 1; }") == wrap("(if a (block (= x 1)))"));
  CHECK(d("if a { x = 1; } else { x = 2; }") == wrap("(if a (block (= x 1)) (block (= x 2)))"));
  CHECK(d("if a { x = 1; } else if b { x = 2; } else { x = 3; }") ==
        wrap("(if a (block (= x 1)) (if b (block (= x 2)) (block (= x 3))))"));
  CHECK(d("while x < 3 { x += 1; break; continue; }") == wrap("(while (< x 3) (block (+= x 1) (break) (continue)))"));
  CHECK(d("{ rest 1; }") == wrap("(block (rest 1))"));
  CHECK(d("if f(x) { }") == wrap("(if (call f x) (block))"));
}

TEST_CASE("parser: a representative program parses without errors", "[lang][parser]") {
  const std::string src = R"(// chorus
tempo 120;
meter 4/4;
const lyric = "あ";

pattern phrase(root: int) {
  for i in 0..4 {
    @id("n") note C4 1/4 lyric;
    rest 1/8;
  }
}

track vocal {
  part verse {
    phrase(60);
    if true { rest 1; } else { rest 2; }
  }
}
)";
  const auto r = parse(src);
  CHECK_FALSE(r.has_errors());
  CHECK(r.diagnostics.empty());
  CHECK(r.program.stmts.size() == 5);
}

TEST_CASE("parser: syntax errors give one diagnostic and recover", "[lang][parser]") {
  SECTION("missing expression") {
    const auto r = parse("let x = ;");
    CHECK(r.has_errors());
    REQUIRE(r.diagnostics.size() == 1);
    CHECK(r.diagnostics[0].code == "parse.expected-expression");
    CHECK(dump(r.program) == wrap("(let x <error>)"));
  }
  SECTION("missing semicolon does not swallow the next statement") {
    CHECK(codes("let x = 1 let y = 2;") == std::vector<std::string>{"parse.expected-token"});
    CHECK(d("let x = 1 let y = 2;") == wrap("(let x 1) (let y 2)"));
  }
  SECTION("later statements still parse after an error") {
    CHECK(d("let x = ; note C4 1/4;") == wrap("(let x <error>) (note C4 (/ 1 4))"));
  }
  SECTION("independent errors are each reported once") {
    CHECK(codes("let a = ; let b = ; rest 1;").size() == 2);
  }
  SECTION("an error does not cascade within one statement") {
    CHECK(codes("let x = (1 + ;").size() == 1);
    CHECK(codes("let = = = ;").size() == 1);
  }
  SECTION("a bad statement header skips its whole body") {
    const auto r = parse("track { rest 1; } rest 2;");
    CHECK(r.diagnostics.size() == 1);
    CHECK(r.diagnostics[0].code == "parse.expected-identifier");
    CHECK(r.program.stmts.size() == 2);
    CHECK(dump(r.program).ends_with("(rest 2))"));
  }
  SECTION("errors inside a block leave the rest of the block intact") {
    CHECK(d("track a { let x = ; rest 1; }") == wrap("(track a (block (let x <error>) (rest 1)))"));
  }
  SECTION("else without if") {
    CHECK(codes("else { }").size() >= 1);
  }
  SECTION("reserved keywords") {
    CHECK(codes("match x;") == std::vector<std::string>{"parse.reserved-keyword"});
    CHECK(d("enum E; rest 1;").find("(rest 1)") != std::string::npos);
  }
  SECTION("stray closing brace") {
    CHECK(codes("}") == std::vector<std::string>{"parse.unmatched-brace"});
    CHECK(d("} rest 1;") == wrap("(rest 1)"));
  }
  SECTION("unclosed block reports where it was opened") {
    const auto r = parse("track a { rest 1;");
    REQUIRE(r.diagnostics.size() == 2);
    CHECK(r.diagnostics[0].severity == Severity::Error);
    CHECK(r.diagnostics[0].message.find("'}'") != std::string::npos);
    CHECK(r.diagnostics[1].severity == Severity::Note);
    CHECK(r.diagnostics[1].span.offset == 8);
    CHECK(r.has_errors());
  }
  SECTION("a call-looking duration is a known ambiguity") {
    CHECK(parse("note x (1/4);").has_errors());   // parsed as the call x(1/4); use literals or parentheses
    CHECK_FALSE(parse("note C4 (1/4);").has_errors());   // literals are not callable
    CHECK(d("note C4 1/4 [1];") == wrap("(note C4 (/ 1 4) (list 1))"));
  }
}

TEST_CASE("parser: lexer errors are reported once and do not cascade", "[lang][parser]") {
  const auto r = parse("let x = $;");
  REQUIRE(r.diagnostics.size() == 1);
  CHECK(r.diagnostics[0].code == "lex.unexpected-character");
  CHECK(parse("let x = 1; \"unterminated\nrest 1;").diagnostics.size() == 1);
  CHECK(d("let x = 1; $ rest 2;").find("(rest 2)") != std::string::npos);
}

TEST_CASE("parser: nesting is bounded", "[lang][parser]") {
  auto too_deep = [](const std::string& src) {
    const auto r = parse(src);
    int n = 0;
    for (const auto& dg : r.diagnostics) n += dg.code == "parse.too-deeply-nested" ? 1 : 0;
    return n;
  };
  CHECK(too_deep("let x = " + std::string(10000, '(') + "1;") == 1);
  CHECK(too_deep("let x = " + std::string(10000, '[') + ";") == 1);
  CHECK(too_deep("let x = " + std::string(10000, '-') + "1;") == 1);
  std::string blocks;
  for (int i = 0; i < 5000; ++i) blocks += "{ ";
  CHECK(too_deep(blocks) == 1);
  CHECK(too_deep(std::string(10000, '@')) <= 1);
  // Reasonable nesting is fine.
  CHECK_FALSE(parse("let x = " + std::string(40, '(') + "1" + std::string(40, ')') + ";").has_errors());
}

TEST_CASE("parser: spans and node ids", "[lang][parser]") {
  const std::string src = "let x = 1;\n  track a { rest 1/4; }";
  const auto r = parse(src);
  REQUIRE(r.program.stmts.size() == 2);
  const auto& let = *r.program.stmts[0];
  CHECK(let.span == Span{0, 10, 1, 1});
  const auto& track = *r.program.stmts[1];
  CHECK(track.span.offset == 13);
  CHECK(track.span.line == 2);
  CHECK(track.span.column == 3);
  CHECK(track.span.end() == src.size());

  const auto& init = *std::get<LetStmt>(let.node).init;
  CHECK(init.span == Span{8, 1, 1, 9});

  const auto e = parse("let y = 1 + 2 * 3;");
  const auto& bin = *std::get<LetStmt>(e.program.stmts[0]->node).init;
  CHECK(bin.span == Span{8, 9, 1, 9});

  CHECK(let.id.value != 0);
  CHECK(let.id != track.id);
  CHECK(init.id != let.id);
}

TEST_CASE("parser: node ids are deterministic", "[lang][parser]") {
  const std::string src = "track a { for i in 0..3 { note C4 1/4; } }";
  CHECK(parse(src).program.stmts[0]->id == parse(src).program.stmts[0]->id);
}

TEST_CASE("parser: terminates with bounded diagnostics on arbitrary token soup", "[lang][parser]") {
  std::uint64_t state = 0x1234567890ABCDEFULL;
  auto next = [&] {
    state = state * 6364136223846793005ULL + 1442695040888963407ULL;
    return static_cast<std::uint32_t>(state >> 33);
  };
  const std::vector<std::string> pieces = {
      "let ", "const ", "fn ", "pattern ", "track ", "part ", "section ", "tempo ", "meter ", "note ", "rest ",
      "if ", "else ", "for ", "in ", "while ", "return ", "break ", "continue ", "match ", "x ", "y ", "C4 ", "1 ",
      "2.5 ", "\"s\" ", "\"u ", "+ ", "- ", "* ", "/ ", "** ", "= ", "== ", "+= ", ".. ", "..= ", ". ", ", ", "; ",
      ": ", ":: ", "-> ", "( ", ") ", "{ ", "} ", "[ ", "] ", "@ ", "$ ", "|| ", "&& ", "! ", "\n", "// c\n"};
  for (int round = 0; round < 1500; ++round) {
    std::string src;
    const auto n = next() % 40;
    for (std::uint32_t i = 0; i < n; ++i) src += pieces[next() % pieces.size()];
    INFO("round " << round << ": " << src);
    const auto r = parse(src);
    for (const auto& s : r.program.stmts) {
      REQUIRE(s != nullptr);
      CHECK(s->span.end() <= src.size());
    }
    for (const auto& dg : r.diagnostics) CHECK(dg.span.end() <= src.size());
    if (r.has_errors()) CHECK_FALSE(r.diagnostics.empty());
    (void)dump(r.program);
  }
}

TEST_CASE("parser: mutations of a valid program never crash", "[lang][parser]") {
  const std::string base = "tempo 120; track v { part p { for i in 0..4 { @id(\"n\") note C4 1/4 \"あ\"; rest 1/8; } } }";
  std::uint64_t state = 42;
  auto next = [&] {
    state = state * 6364136223846793005ULL + 1442695040888963407ULL;
    return static_cast<std::uint32_t>(state >> 33);
  };
  for (int round = 0; round < 1500; ++round) {
    std::string src = base;
    for (int m = 0; m < 3; ++m) {
      const auto pos = next() % (src.size() + 1);
      if (next() % 2 == 0 && pos < src.size()) {
        src.erase(pos, 1 + next() % 3);
      } else {
        src.insert(pos, std::string(1, "{}()[];,.@\"$ -=*/ x1"[next() % 21]));
      }
    }
    INFO("round " << round << ": " << src);
    const auto r = parse(src);
    for (const auto& s : r.program.stmts) CHECK(s->span.end() <= src.size());
    (void)dump(r.program);
  }
}
