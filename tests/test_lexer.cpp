#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <string>
#include <vector>

#include <lvce/lang/lexer.hpp>

using namespace lvce::lang;
using K = TokenKind;

namespace {

std::vector<K> kinds(std::string_view src, const LexOptions& opt = {}) {
  std::vector<K> out;
  for (const auto& t : lex(src, opt).tokens) out.push_back(t.kind);
  return out;
}

std::vector<K> with_eof(std::vector<K> v) {
  v.push_back(K::EndOfFile);
  return v;
}

std::string code_of(std::string_view src) {
  const auto r = lex(src);
  return r.diagnostics.empty() ? std::string() : r.diagnostics.front().code;
}

template <class T>
T value_of(std::string_view src, std::size_t index = 0) {
  return std::get<T>(lex(src).tokens.at(index).value);
}

}  // namespace

TEST_CASE("lexer: empty and whitespace-only input", "[lang][lexer]") {
  CHECK(kinds("") == with_eof({}));
  CHECK(kinds("  \t\r\n\v\f ") == with_eof({}));
  const auto r = lex("");
  CHECK(r.tokens.size() == 1);
  CHECK_FALSE(r.has_errors());
}

TEST_CASE("lexer: identifiers and keywords", "[lang][lexer]") {
  CHECK(kinds("foo _bar baz9") == with_eof({K::Identifier, K::Identifier, K::Identifier}));
  CHECK(kinds("let const fn pattern") == with_eof({K::KwLet, K::KwConst, K::KwFn, K::KwPattern}));
  CHECK(kinds("track part section tempo meter note rest") ==
        with_eof({K::KwTrack, K::KwPart, K::KwSection, K::KwTempo, K::KwMeter, K::KwNote, K::KwRest}));
  CHECK(kinds("if else for in while return break continue true false") ==
        with_eof({K::KwIf, K::KwElse, K::KwFor, K::KwIn, K::KwWhile, K::KwReturn, K::KwBreak, K::KwContinue,
                  K::KwTrue, K::KwFalse}));
  CHECK(kinds("match enum module use type") ==
        with_eof({K::KwMatch, K::KwEnum, K::KwModule, K::KwUse, K::KwType}));
  // Keywords are whole words only.
  CHECK(kinds("letter lets notes in_") == with_eof({K::Identifier, K::Identifier, K::Identifier, K::Identifier}));
  CHECK(kinds("Let LET") == with_eof({K::Identifier, K::Identifier}));
}

TEST_CASE("lexer: non-ASCII identifiers", "[lang][lexer]") {
  const std::string src = "歌詞 ありがとう café";
  const auto r = lex(src);
  REQUIRE(r.tokens.size() == 4);
  CHECK(r.tokens[0].kind == K::Identifier);
  CHECK(r.tokens[0].text(src) == "歌詞");
  CHECK(r.tokens[1].text(src) == "ありがとう");
  CHECK(r.tokens[2].text(src) == "café");
  CHECK_FALSE(r.has_errors());
}

TEST_CASE("lexer: Unicode spaces and BOM are whitespace", "[lang][lexer]") {
  CHECK(kinds("\xEF\xBB\xBF" "a\xE3\x80\x80" "b\xC2\xA0" "c") ==
        with_eof({K::Identifier, K::Identifier, K::Identifier}));
}

TEST_CASE("lexer: note literals", "[lang][lexer]") {
  CHECK(kinds("C4 C#4 C-1 G9 A0 F#-1") ==
        with_eof({K::NoteLiteral, K::NoteLiteral, K::NoteLiteral, K::NoteLiteral, K::NoteLiteral, K::NoteLiteral}));
  CHECK(value_of<std::int64_t>("C4") == 60);
  CHECK(value_of<std::int64_t>("C#4") == 61);
  CHECK(value_of<std::int64_t>("C-1") == 0);
  CHECK(value_of<std::int64_t>("G9") == 127);
  CHECK(value_of<std::int64_t>("A4") == 69);

  SECTION("shapes that are not notes are identifiers") {
    CHECK(kinds("C4x") == with_eof({K::Identifier}));
    CHECK(kinds("C10") == with_eof({K::Identifier}));  // out of MIDI range, no '#'
    CHECK(kinds("Db4") == with_eof({K::Identifier}));  // flats are not note literals
    CHECK(kinds("H4") == with_eof({K::Identifier}));
    CHECK(kinds("c4") == with_eof({K::Identifier}));
    CHECK(kinds("C") == with_eof({K::Identifier}));
    CHECK(kinds("C_4") == with_eof({K::Identifier}));
    CHECK(kinds("C04") == with_eof({K::Identifier}));  // not the canonical spelling
    CHECK(kinds("C-0") == with_eof({K::Identifier, K::Minus, K::IntLiteral}));  // C0 is spelled "C0"
  }
  SECTION("sharp-shaped but invalid is an error") {
    CHECK(kinds("E#4") == with_eof({K::Error}));
    CHECK(code_of("E#4") == "lex.invalid-note");
    CHECK(kinds("G#9") == with_eof({K::Error}));
    CHECK(kinds("C#4 C4") == with_eof({K::NoteLiteral, K::NoteLiteral}));
  }
  SECTION("a note ends at punctuation") {
    CHECK(kinds("[C4,E4]") ==
          with_eof({K::LBracket, K::NoteLiteral, K::Comma, K::NoteLiteral, K::RBracket}));
  }
}

TEST_CASE("lexer: integer literals", "[lang][lexer]") {
  CHECK(kinds("0 42 1_000") == with_eof({K::IntLiteral, K::IntLiteral, K::IntLiteral}));
  CHECK(value_of<std::int64_t>("42") == 42);
  CHECK(value_of<std::int64_t>("1_000_000") == 1000000);
  CHECK(value_of<std::int64_t>("9223372036854775807") == INT64_MAX);
  CHECK(code_of("9223372036854775808") == "lex.integer-out-of-range");
  CHECK(kinds("9223372036854775808") == with_eof({K::Error}));
}

TEST_CASE("lexer: float literals", "[lang][lexer]") {
  CHECK(value_of<double>("1.5") == 1.5);
  CHECK(value_of<double>("0.25") == 0.25);
  CHECK(value_of<double>("1e3") == 1000.0);
  CHECK(value_of<double>("2.5E-1") == 0.25);
  CHECK(value_of<double>("1_0.5") == 10.5);
  CHECK(kinds("1.5") == with_eof({K::FloatLiteral}));
  CHECK(code_of("1e999") == "lex.float-out-of-range");

  SECTION("a dot needs a digit after it to belong to the number") {
    CHECK(kinds("1..5") == with_eof({K::IntLiteral, K::DotDot, K::IntLiteral}));
    CHECK(kinds("1..=5") == with_eof({K::IntLiteral, K::DotDotEq, K::IntLiteral}));
    CHECK(kinds("1.foo") == with_eof({K::IntLiteral, K::Dot, K::Identifier}));
    CHECK(kinds(".5") == with_eof({K::Dot, K::IntLiteral}));
  }
  SECTION("separator misuse") {
    CHECK(kinds("1__0") == with_eof({K::Error}));
    CHECK(kinds("1_") == with_eof({K::Error}));
  }
  SECTION("letters glued to a number are an error, hex is unsupported") {
    CHECK(code_of("4th") == "lex.invalid-number-suffix");
    CHECK(code_of("0x10") == "lex.invalid-number-suffix");
    CHECK(kinds("1e") == with_eof({K::Error}));
    CHECK(kinds("4th x") == with_eof({K::Error, K::Identifier}));
  }
  SECTION("minus is an operator, never part of a literal") {
    CHECK(kinds("-1") == with_eof({K::Minus, K::IntLiteral}));
  }
}

TEST_CASE("lexer: string literals", "[lang][lexer]") {
  CHECK(value_of<std::string>(R"("hello")") == "hello");
  CHECK(value_of<std::string>(R"("")") == "");
  CHECK(value_of<std::string>(R"("a\nb\tc\\d\"e\0")") == std::string("a\nb\tc\\d\"e\0", 10));
  CHECK(value_of<std::string>(R"("\u{41}\u{3042}\u{1F3A4}")") == "A\xE3\x81\x82\xF0\x9F\x8E\xA4");
  CHECK(value_of<std::string>("\"あいう\"") == "あいう");
  CHECK_FALSE(lex(R"("\u{3042}")").has_errors());

  SECTION("token text keeps the raw source, value is decoded") {
    const std::string src = R"("a\nb")";
    const auto r = lex(src);
    CHECK(r.tokens[0].text(src) == src);
  }
  SECTION("unterminated") {
    CHECK(code_of("\"abc") == "lex.unterminated-string");
    CHECK(kinds("\"abc") == with_eof({K::Error}));
    // A string stops at the end of the line, so lexing resumes on the next one.
    CHECK(kinds("\"abc\nlet") == with_eof({K::Error, K::KwLet}));
    CHECK(kinds("\"abc\\") == with_eof({K::Error}));
  }
  SECTION("bad escapes are reported but the string survives") {
    auto r = lex(R"("a\qb")");
    CHECK(r.has_errors());
    CHECK(r.diagnostics.front().code == "lex.invalid-escape");
    CHECK(r.tokens[0].kind == K::StringLiteral);
    CHECK(std::get<std::string>(r.tokens[0].value) == "ab");
    CHECK(code_of(R"("\u{110000}")") == "lex.invalid-escape");
    CHECK(code_of(R"("\u{D800}")") == "lex.invalid-escape");
    CHECK(code_of(R"("\u{}")") == "lex.invalid-escape");
    CHECK(code_of(R"("\u{1234567}")") == "lex.invalid-escape");
    CHECK(code_of(R"("\u41")") == "lex.invalid-escape");
  }
  SECTION("control characters and invalid UTF-8 inside strings") {
    CHECK(code_of(std::string("\"a\x01") + "b\"") == "lex.control-character");
    CHECK(lex("\"a\tb\"").diagnostics.empty());
    const auto r = lex("\"a\xFF" "b\"");
    CHECK(r.diagnostics.front().code == "lex.invalid-utf8");
    CHECK(std::get<std::string>(r.tokens[0].value) == "a\xEF\xBF\xBD" "b");
  }
}

TEST_CASE("lexer: comments", "[lang][lexer]") {
  CHECK(kinds("a // x\nb") == with_eof({K::Identifier, K::Identifier}));
  CHECK(kinds("a /* x */ b") == with_eof({K::Identifier, K::Identifier}));
  CHECK(kinds("a /* x /* nested */ still */ b") == with_eof({K::Identifier, K::Identifier}));
  CHECK(kinds("a / b") == with_eof({K::Identifier, K::Slash, K::Identifier}));

  LexOptions keep;
  keep.emit_comments = true;
  CHECK(kinds("a // x\n/* y */ b", keep) ==
        with_eof({K::Identifier, K::LineComment, K::BlockComment, K::Identifier}));
  const std::string src = "// hi\nx";
  const auto r = lex(src, keep);
  CHECK(r.tokens[0].text(src) == "// hi");  // the line break is not part of the comment
  CHECK(r.tokens[1].span.line == 2);

  SECTION("unterminated block comment") {
    CHECK(code_of("a /* never closed") == "lex.unterminated-comment");
    CHECK(code_of("/* /* inner */") == "lex.unterminated-comment");
    CHECK(kinds("a /* never closed") == with_eof({K::Identifier}));
  }
  SECTION("comment markers inside strings are text") {
    CHECK(kinds(R"("// not a comment")") == with_eof({K::StringLiteral}));
  }
  SECTION("a line comment ending a file without newline") {
    CHECK(kinds("a // end") == with_eof({K::Identifier}));
  }
}

TEST_CASE("lexer: operators and punctuation use longest match", "[lang][lexer]") {
  CHECK(kinds("+ - * / % ** = == != < <= > >= && || ! += -= *= /= %= -> => . .. ..= , ; : :: ( ) { } [ ] | ~ @") ==
        with_eof({K::Plus,     K::Minus,    K::Star,      K::Slash,    K::Percent,  K::StarStar, K::Eq,
                  K::EqEq,     K::BangEq,   K::Lt,        K::LtEq,     K::Gt,       K::GtEq,     K::AmpAmp,
                  K::PipePipe, K::Bang,     K::PlusEq,    K::MinusEq,  K::StarEq,   K::SlashEq,  K::PercentEq,
                  K::Arrow,    K::FatArrow, K::Dot,       K::DotDot,   K::DotDotEq, K::Comma,    K::Semicolon,
                  K::Colon,    K::ColonColon, K::LParen,  K::RParen,   K::LBrace,   K::RBrace,   K::LBracket,
                  K::RBracket, K::Pipe,     K::Tilde,     K::At}));
  CHECK(kinds("a<=b") == with_eof({K::Identifier, K::LtEq, K::Identifier}));
  CHECK(kinds("a<-b") == with_eof({K::Identifier, K::Lt, K::Minus, K::Identifier}));
  CHECK(kinds("a**=b") == with_eof({K::Identifier, K::StarStar, K::Eq, K::Identifier}));
  CHECK(kinds("a...b") == with_eof({K::Identifier, K::DotDot, K::Dot, K::Identifier}));
  CHECK(kinds("a:::b") == with_eof({K::Identifier, K::ColonColon, K::Colon, K::Identifier}));
  CHECK(kinds("|||") == with_eof({K::PipePipe, K::Pipe}));
}

TEST_CASE("lexer: invalid input becomes Error tokens and lexing continues", "[lang][lexer]") {
  SECTION("unexpected characters") {
    CHECK(kinds("a $ b") == with_eof({K::Identifier, K::Error, K::Identifier}));
    CHECK(code_of("$") == "lex.unexpected-character");
    CHECK(kinds("#") == with_eof({K::Error}));
    CHECK(kinds("a & b") == with_eof({K::Identifier, K::Error, K::Identifier}));
    CHECK(kinds("`") == with_eof({K::Error}));
    CHECK(kinds("\\") == with_eof({K::Error}));
  }
  SECTION("control characters, including NUL") {
    CHECK(kinds(std::string("a\0b", 3)) == with_eof({K::Identifier, K::Error, K::Identifier}));
    CHECK(kinds("a\x01" "b") == with_eof({K::Identifier, K::Error, K::Identifier}));
    CHECK(kinds("a\x7F" "b") == with_eof({K::Identifier, K::Error, K::Identifier}));
  }
  SECTION("invalid UTF-8 is merged into one error per run") {
    CHECK(kinds("a \xFF\xFE\xFD b") == with_eof({K::Identifier, K::Error, K::Identifier}));
    CHECK(code_of("\xFF") == "lex.invalid-utf8");
    CHECK(kinds("\xC3") == with_eof({K::Error}));                // truncated
    CHECK(kinds("\xC0\x80") == with_eof({K::Error}));            // overlong
    CHECK(kinds("\xED\xA0\x80") == with_eof({K::Error}));        // surrogate
    CHECK(kinds("\xF4\x90\x80\x80") == with_eof({K::Error}));    // > U+10FFFF
    CHECK(kinds("\xE3\x81") == with_eof({K::Error}));            // truncated 3-byte
  }
  SECTION("every diagnostic points at the offending bytes") {
    const std::string src = "let x = $;";
    const auto r = lex(src);
    REQUIRE(r.diagnostics.size() == 1);
    CHECK(r.diagnostics[0].span.offset == 8);
    CHECK(r.diagnostics[0].span.length == 1);
    CHECK(r.diagnostics[0].span.column == 9);
  }
}

TEST_CASE("lexer: positions", "[lang][lexer]") {
  SECTION("line and column are 1-based") {
    const auto r = lex("let x\n  y");
    CHECK(r.tokens[0].span == Span{0, 3, 1, 1});
    CHECK(r.tokens[1].span == Span{4, 1, 1, 5});
    CHECK(r.tokens[2].span == Span{8, 1, 2, 3});
  }
  SECTION("CRLF, LF and lone CR each count as one line break") {
    const auto r = lex("a\r\nb\rc\nd");
    CHECK(r.tokens[0].span.line == 1);
    CHECK(r.tokens[1].span.line == 2);
    CHECK(r.tokens[2].span.line == 3);
    CHECK(r.tokens[3].span.line == 4);
    CHECK(r.tokens[3].span.column == 1);
  }
  SECTION("columns count code points, offsets count bytes") {
    const std::string src = "歌 x";  // 歌 is 3 bytes
    const auto r = lex(src);
    CHECK(r.tokens[0].span == Span{0, 3, 1, 1});
    CHECK(r.tokens[1].span == Span{4, 1, 1, 3});
  }
  SECTION("astral code points are one column") {
    const auto r = lex("\"\xF0\x9F\x8E\xA4\" x");  // "🎤" x
    CHECK(r.tokens[1].span.column == 5);
  }
  SECTION("a string token that ends the line") {
    const auto r = lex("\"a\"\nb");
    CHECK(r.tokens[1].span.line == 2);
  }
  SECTION("EndOfFile sits at the end of the text") {
    const auto r = lex("ab\ncd");
    CHECK(r.tokens.back().kind == K::EndOfFile);
    CHECK(r.tokens.back().span == Span{5, 0, 2, 3});
  }
  SECTION("multi-line comments advance the line counter") {
    const auto r = lex("/* a\nb\nc */ x");
    CHECK(r.tokens[0].span.line == 3);
    CHECK(r.tokens[0].span.column == 6);
  }
}

TEST_CASE("LineIndex", "[lang][lexer]") {
  const LineIndex idx("ab\r\ncd\nef\rg");
  CHECK(idx.line_count() == 4);
  CHECK(idx.locate(0) == LineColumn{1, 1});
  CHECK(idx.locate(2) == LineColumn{1, 3});
  CHECK(idx.locate(4) == LineColumn{2, 1});
  CHECK(idx.locate(7) == LineColumn{3, 1});
  CHECK(idx.locate(10) == LineColumn{4, 1});
  CHECK(idx.locate(11) == LineColumn{4, 2});
  CHECK(idx.locate(9999) == LineColumn{4, 2});  // clamped
  CHECK(LineIndex("").locate(0) == LineColumn{1, 1});
  CHECK(LineIndex("歌x").locate(3) == LineColumn{1, 2});
  // An index built from a temporary stays valid.
  auto make = [] { return LineIndex(std::string("a\nb")); };
  CHECK(make().locate(2) == LineColumn{2, 1});
}

TEST_CASE("to_source_location carries file, line and column", "[lang][lexer]") {
  const auto loc = to_source_location(Span{4, 1, 3, 7}, "song.lvce");
  CHECK(loc.file == "song.lvce");
  CHECK(loc.line == 3);
  CHECK(loc.column == 7);
}

TEST_CASE("token kind names", "[lang][lexer]") {
  CHECK(to_string(K::KwLet) == "'let'");
  CHECK(to_string(K::Identifier) == "identifier");
  CHECK(to_string(K::DotDotEq) == "'..='");
  CHECK(is_keyword(K::KwLet));
  CHECK(is_keyword(K::KwType));
  CHECK_FALSE(is_keyword(K::Identifier));
  CHECK_FALSE(is_keyword(K::Plus));
  CHECK(is_comment(K::LineComment));
  CHECK_FALSE(is_comment(K::Error));
}

TEST_CASE("lexer: a representative program", "[lang][lexer]") {
  const std::string src = R"(// chorus
tempo 120;
track vocal {
  part verse {
    for i in 0..4 {
      note C4 1/4 "あ" @id("n1");
      rest 1/8;
    }
  }
}
)";
  const auto r = lex(src);
  CHECK_FALSE(r.has_errors());
  CHECK(r.tokens.size() == 37);
  CHECK(r.tokens[0].kind == K::KwTempo);
  CHECK(r.tokens[0].span.line == 2);
}

TEST_CASE("lexer: structural invariants hold on arbitrary bytes", "[lang][lexer]") {
  std::uint64_t state = 0x9E3779B97F4A7C15ULL;
  auto next = [&] {
    state = state * 6364136223846793005ULL + 1442695040888963407ULL;
    return static_cast<std::uint32_t>(state >> 33);
  };
  const std::string alphabet =
      "abcCDEFG#-_ 019.eE\"\\/*\n\r\t{}()[];:,.+|&<>=!~@%$`\xE3\x81\x82\xFF\xC3\x80";
  for (int round = 0; round < 300; ++round) {
    std::string src;
    const auto n = next() % 80;
    for (std::uint32_t i = 0; i < n; ++i) src.push_back(alphabet[next() % alphabet.size()]);
    LexOptions opt;
    opt.emit_comments = (round % 2) == 0;
    const auto r = lex(src, opt);
    INFO("round " << round);
    REQUIRE_FALSE(r.tokens.empty());
    CHECK(r.tokens.back().kind == K::EndOfFile);
    CHECK(r.tokens.back().span.offset == src.size());
    const LineIndex idx(src);
    std::uint32_t prev_end = 0;
    for (std::size_t i = 0; i < r.tokens.size(); ++i) {
      const auto& t = r.tokens[i];
      if (i + 1 < r.tokens.size()) {
        CHECK(t.kind != K::EndOfFile);
        CHECK(t.span.length > 0);
      }
      CHECK(t.span.offset >= prev_end);       // ordered, non-overlapping
      CHECK(t.span.end() <= src.size());
      CHECK(idx.locate(t.span.offset) == LineColumn{t.span.line, t.span.column});
      prev_end = t.span.end();
    }
    for (const auto& d : r.diagnostics) {
      CHECK(d.span.end() <= src.size());
      CHECK_FALSE(d.code.empty());
      CHECK(idx.locate(d.span.offset) == LineColumn{d.span.line, d.span.column});
    }
  }
}
