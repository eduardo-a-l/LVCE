#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <numeric>
#include <string>
#include <vector>

#include <lvce/phonemizer/kana.hpp>
#include <lvce/phonemizer/phonemizer.hpp>

using namespace lvce::phonemizer;
namespace core = lvce::core;
namespace vb = lvce::voicebank;
namespace fs = std::filesystem;

namespace {

struct TempDir {
  fs::path path;
  TempDir() {
    static int counter = 0;
    path = fs::temp_directory_path() /
           ("lvce_phon_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + "_" + std::to_string(counter++));
    fs::create_directories(path);
  }
  ~TempDir() {
    std::error_code ec;
    fs::remove_all(path, ec);
  }
};

void write(const fs::path& p, const std::string& bytes) {
  fs::create_directories(p.parent_path());
  std::ofstream(p, std::ios::binary) << bytes;
}

// A voicebank whose oto.ini lists the given aliases (samples need not exist for alias resolution).
vb::Voicebank make_bank(TempDir& dir, const std::vector<std::string>& aliases, const std::string& prefix_map = {}) {
  std::string oto;
  int i = 0;
  for (const auto& a : aliases) oto += "s" + std::to_string(i++) + ".wav=" + a + ",10,20,30,40,5\n";
  write(dir.path / "oto.ini", oto);
  if (!prefix_map.empty()) write(dir.path / "prefix.map", prefix_map);
  auto bank = vb::load_voicebank(dir.path);
  REQUIRE(bank.has_value());
  return std::move(*bank);
}

const std::vector<std::string> kCvAliases = {"あ", "- あ", "い", "か", "- か", "さ", "- さ", "く", "- く", "ら", "- ら",
                                              "きゃ", "- きゃ", "ん", "- ん", "ka", "お"};

NoteInput note(std::int64_t start, std::int64_t dur, std::string lyric, int midi = 60, std::uint64_t id = 0) {
  static std::uint64_t counter = 1;
  NoteInput n;
  n.identity = core::EventIdentity::from_source(core::SyntaxNodeId{id ? id : counter++});
  n.start = core::Ticks{start};
  n.duration = core::Ticks{dur};
  n.midi_note = midi;
  n.lyric = std::move(lyric);
  return n;
}

std::vector<std::string> aliases(const PhonemizeResult& r) {
  std::vector<std::string> v;
  for (const auto& e : r.events) v.push_back(e.alias);
  return v;
}
std::vector<std::string> symbols(const PhonemizeResult& r) {
  std::vector<std::string> v;
  for (const auto& e : r.events) v.push_back(e.symbol);
  return v;
}
std::vector<std::string> diag_codes(const PhonemizeResult& r) {
  std::vector<std::string> v;
  for (const auto& d : r.diagnostics) v.push_back(d.code);
  return v;
}

PhonemizeResult run(const vb::Voicebank& bank, const std::vector<NoteInput>& notes) {
  return make_phonemizer("ja-cv")->phonemize(notes, bank);
}

using V = std::vector<std::string>;

}  // namespace

TEST_CASE("phonemizer module links", "[smoke]") {
  REQUIRE(module_name() == "phonemizer");
}

TEST_CASE("kana: hiragana and katakana conversion", "[phonemizer][kana]") {
  CHECK(kana::to_hiragana("カタカナ") == "かたかな");
  CHECK(kana::to_katakana("ひらがな") == "ヒラガナ");
  CHECK(kana::to_hiragana("ヴァ") == "ゔぁ");
  CHECK(kana::to_hiragana("abc あ 重") == "abc あ 重");  // everything else is untouched
  CHECK(kana::to_katakana("ー") == "ー");
  CHECK(kana::to_hiragana("") == "");
}

TEST_CASE("kana: splitting into morae", "[phonemizer][kana]") {
  using M = std::vector<std::string>;
  CHECK(kana::split_morae("か") == M{"か"});
  CHECK(kana::split_morae("きゃ") == M{"きゃ"});
  CHECK(kana::split_morae("さくら") == M{"さ", "く", "ら"});
  CHECK(kana::split_morae("きゃくしゃ") == M{"きゃ", "く", "しゃ"});
  CHECK(kana::split_morae("カタカナ") == M{"カ", "タ", "カ", "ナ"});
  CHECK(kana::split_morae("かー") == M{"か", "ー"});
  CHECK(kana::split_morae("がっこう") == M{"が", "っ", "こ", "う"});
  CHECK(kana::split_morae("ふぁ") == M{"ふぁ"});
  CHECK(kana::split_morae("ゃ") == M{"ゃ"});          // a lone small kana stands alone
  CHECK(kana::split_morae("きゃゃ") == M{"きゃ", "ゃ"});
  CHECK(kana::split_morae(" か　さ\t") == M{"か", "さ"});  // white space (including U+3000) is dropped
  CHECK(kana::split_morae("") == M{});
  CHECK(kana::split_morae("重音") == M{"重", "音"});
  CHECK(kana::split_morae("a\xFF" "b") == M{"a", "\xFF", "b"});
  CHECK(kana::is_long_vowel_mark("ー"));
  CHECK_FALSE(kana::is_long_vowel_mark("あ"));
}

TEST_CASE("kana: the vowel a mora ends on", "[phonemizer][kana]") {
  CHECK(kana::vowel_of("か") == "あ");
  CHECK(kana::vowel_of("き") == "い");
  CHECK(kana::vowel_of("く") == "う");
  CHECK(kana::vowel_of("け") == "え");
  CHECK(kana::vowel_of("こ") == "お");
  CHECK(kana::vowel_of("きゃ") == "あ");
  CHECK(kana::vowel_of("きゅ") == "う");
  CHECK(kana::vowel_of("きょ") == "お");
  CHECK(kana::vowel_of("ふぃ") == "い");
  CHECK(kana::vowel_of("カ") == "あ");
  CHECK(kana::vowel_of("を") == "お");
  CHECK(kana::vowel_of("わ") == "あ");
  CHECK(kana::vowel_of("ん") == std::nullopt);
  CHECK(kana::vowel_of("っ") == std::nullopt);
  CHECK(kana::vowel_of("ー") == std::nullopt);
  CHECK(kana::vowel_of("x") == std::nullopt);
  CHECK(kana::vowel_of("") == std::nullopt);
}

TEST_CASE("kana: romaji to kana", "[phonemizer][kana]") {
  CHECK(kana::romaji_to_kana("ka") == "か");
  CHECK(kana::romaji_to_kana("KA") == "か");
  CHECK(kana::romaji_to_kana("sakura") == "さくら");
  CHECK(kana::romaji_to_kana("kya") == "きゃ");
  CHECK(kana::romaji_to_kana("shi") == "し");
  CHECK(kana::romaji_to_kana("si") == "し");
  CHECK(kana::romaji_to_kana("chi") == "ち");
  CHECK(kana::romaji_to_kana("tsu") == "つ");
  CHECK(kana::romaji_to_kana("fu") == "ふ");
  CHECK(kana::romaji_to_kana("ja") == "じゃ");
  CHECK(kana::romaji_to_kana("wo") == "を");
  CHECK(kana::romaji_to_kana("hyo") == "ひょ");
  CHECK(kana::romaji_to_kana("tsa") == "つぁ");
  CHECK(kana::romaji_to_kana("fa") == "ふぁ");
  CHECK(kana::romaji_to_kana("a") == "あ");
  SECTION("ん") {
    CHECK(kana::romaji_to_kana("n") == "ん");
    CHECK(kana::romaji_to_kana("nn") == "ん");
    CHECK(kana::romaji_to_kana("n'") == "ん");
    CHECK(kana::romaji_to_kana("kan") == "かん");
    CHECK(kana::romaji_to_kana("nka") == "んか");
    CHECK(kana::romaji_to_kana("kanna") == "かんな");
    CHECK(kana::romaji_to_kana("kana") == "かな");
    CHECK(kana::romaji_to_kana("konnichiha") == "こんにちは");
  }
  SECTION("sokuon") {
    CHECK(kana::romaji_to_kana("kka") == "っか");
    CHECK(kana::romaji_to_kana("gakkou") == "がっこう");
    CHECK(kana::romaji_to_kana("matcha") == "まっちゃ");
    CHECK(kana::romaji_to_kana("maccha") == "まっちゃ");
    CHECK(kana::romaji_to_kana("zasshi") == "ざっし");
    CHECK(kana::is_sokuon("っ"));
    CHECK(kana::is_sokuon("ッ"));
    CHECK_FALSE(kana::is_sokuon("つ"));
  }
  SECTION("not romaji, or not supported") {
    CHECK(kana::romaji_to_kana("") == std::nullopt);
    CHECK(kana::romaji_to_kana("ka1") == std::nullopt);
    CHECK(kana::romaji_to_kana("kk") == std::nullopt);  // a sokuon needs a syllable after it
    CHECK(kana::romaji_to_kana("kkk") == std::nullopt);
    CHECK(kana::romaji_to_kana("aa") == "ああ");
    CHECK(kana::romaji_to_kana("xyz") == std::nullopt);
    CHECK(kana::romaji_to_kana("か") == std::nullopt);
    CHECK(kana::romaji_to_kana("k") == std::nullopt);
  }
}

TEST_CASE("ja-cv: phrase start prefers '- x', legato uses plain x", "[phonemizer][ja-cv]") {
  TempDir d;
  const auto bank = make_bank(d, kCvAliases);
  SECTION("a phrase of two adjacent notes") {
    const auto r = run(bank, {note(0, 480, "か"), note(480, 480, "さ")});
    CHECK(aliases(r) == V{"- か", "さ"});
    CHECK(r.events[0].phrase_start);
    CHECK_FALSE(r.events[1].phrase_start);
    CHECK(r.diagnostics.empty());
  }
  SECTION("a rest between notes starts a new phrase") {
    const auto r = run(bank, {note(0, 480, "か"), note(960, 480, "さ")});
    CHECK(aliases(r) == V{"- か", "- さ"});
  }
  SECTION("overlapping notes count as legato") {
    CHECK(aliases(run(bank, {note(0, 480, "か"), note(400, 480, "さ")})) == V{"- か", "さ"});
  }
  SECTION("timing and linkage to the note") {
    const auto n1 = note(100, 480, "か");
    const auto n2 = note(580, 240, "さ");
    const auto r = run(bank, {n1, n2});
    REQUIRE(r.events.size() == 2);
    CHECK(r.events[0].note == n1.identity);
    CHECK(r.events[0].index == 0);
    CHECK(r.events[0].start.value == 100);
    CHECK(r.events[0].duration.value == 480);
    CHECK(r.events[1].start.value == 580);
    CHECK(r.events[1].duration.value == 240);
    CHECK(r.events[0].resolved());
    REQUIRE(r.events[0].entry.has_value());
    CHECK(bank.at(*r.events[0].entry).oto.alias == "- か");
  }
  SECTION("input order does not matter") {
    const auto r = run(bank, {note(480, 480, "さ"), note(0, 480, "か")});
    CHECK(aliases(r) == V{"- か", "さ"});
  }
  SECTION("when the bank has no '- x' aliases, plain x is used") {
    TempDir d2;
    const auto plain = make_bank(d2, {"か", "さ"});
    const auto r = run(plain, {note(0, 480, "か")});
    CHECK(aliases(r) == V{"か"});
    CHECK(r.diagnostics.empty());
  }
}

TEST_CASE("ja-cv: spellings", "[phonemizer][ja-cv]") {
  TempDir d;
  const auto bank = make_bank(d, kCvAliases);
  SECTION("katakana lyric falls back to the hiragana alias; the symbol stays as written") {
    const auto r = run(bank, {note(0, 480, "カ")});
    CHECK(aliases(r) == V{"- か"});
    CHECK(symbols(r) == V{"カ"});
  }
  SECTION("hiragana lyric falls back to a katakana-only bank") {
    TempDir d2;
    const auto kata = make_bank(d2, {"カ", "- カ"});
    CHECK(aliases(run(kata, {note(0, 480, "か")})) == V{"- カ"});
  }
  SECTION("a romaji lyric is converted to kana") {
    const auto r = run(bank, {note(0, 480, "sa")});
    CHECK(aliases(r) == V{"- さ"});
    CHECK(symbols(r) == V{"さ"});
  }
  SECTION("an alias written exactly as in a romaji bank wins over conversion") {
    const auto r = run(bank, {note(0, 480, "ka")});  // the bank has the alias 'ka' but no '- ka'
    CHECK(aliases(r) == V{"ka"});
    CHECK(symbols(r) == V{"ka"});
  }
  SECTION("small-kana combinations are one unit") {
    CHECK(aliases(run(bank, {note(0, 480, "きゃ")})) == V{"- きゃ"});
    CHECK(aliases(run(bank, {note(0, 480, "kya")})) == V{"- きゃ"});
  }
  SECTION("ん") {
    CHECK(aliases(run(bank, {note(0, 480, "ん")})) == V{"- ん"});
    CHECK(aliases(run(bank, {note(0, 480, "n")})) == V{"- ん"});
  }
  SECTION("surrounding white space is ignored") {
    CHECK(aliases(run(bank, {note(0, 480, "  か \n")})) == V{"- か"});
  }
}

TEST_CASE("ja-cv: several syllables in one note share its duration", "[phonemizer][ja-cv]") {
  TempDir d;
  const auto bank = make_bank(d, kCvAliases);
  SECTION("equal shares") {
    const auto r = run(bank, {note(100, 960, "さくら")});
    CHECK(aliases(r) == V{"- さ", "く", "ら"});
    REQUIRE(r.events.size() == 3);
    CHECK(r.events[0].start.value == 100);
    CHECK(r.events[1].start.value == 420);
    CHECK(r.events[2].start.value == 740);
    for (const auto& e : r.events) CHECK(e.duration.value == 320);
    CHECK(r.events[2].index == 2);
    CHECK(r.events[0].note == r.events[2].note);
  }
  SECTION("the last syllable absorbs the remainder, so nothing is lost") {
    const auto r = run(bank, {note(0, 1000, "さくら")});
    REQUIRE(r.events.size() == 3);
    CHECK(r.events[0].duration.value == 333);
    CHECK(r.events[1].duration.value == 333);
    CHECK(r.events[2].duration.value == 334);
    std::int64_t total = 0;
    for (const auto& e : r.events) total += e.duration.value;
    CHECK(total == 1000);
    CHECK(r.events[2].start.value + r.events[2].duration.value == 1000);
  }
  SECTION("romaji works the same way") {
    CHECK(symbols(run(bank, {note(0, 960, "sakura")})) == V{"さ", "く", "ら"});
  }
  SECTION("a note too short for its syllables keeps only what fits") {
    const auto r = run(bank, {note(0, 2, "さくら")});
    CHECK(r.events.size() == 2);
    CHECK(diag_codes(r) == V{"phonemizer.too-many-morae"});
  }
  SECTION("a following note is legato after a multi-syllable note") {
    CHECK(aliases(run(bank, {note(0, 960, "さく"), note(960, 480, "ら")})) == V{"- さ", "く", "ら"});
  }
}

TEST_CASE("ja-cv: long vowel mark", "[phonemizer][ja-cv]") {
  TempDir d;
  const auto bank = make_bank(d, kCvAliases);
  SECTION("inside a note") {
    const auto r = run(bank, {note(0, 960, "かー")});
    CHECK(aliases(r) == V{"- か", "あ"});
    CHECK(symbols(r) == V{"か", "あ"});
  }
  SECTION("as its own note") {
    const auto r = run(bank, {note(0, 480, "か"), note(480, 480, "ー")});
    CHECK(aliases(r) == V{"- か", "あ"});
  }
  SECTION("after a rest it takes the phrase-start form") {
    CHECK(aliases(run(bank, {note(0, 480, "か"), note(960, 480, "ー")})) == V{"- か", "- あ"});
  }
  SECTION("the vowel comes from the previous phoneme") {
    const auto r = run(bank, {note(0, 480, "き"), note(480, 480, "ー")});
    CHECK(symbols(r) == V{"き", "い"});
  }
  SECTION("with nothing to repeat") {
    CHECK(diag_codes(run(bank, {note(0, 480, "ー")})) == V{"phonemizer.long-vowel-without-vowel"});
    CHECK(diag_codes(run(bank, {note(0, 480, "ん"), note(480, 480, "ー")})) == V{"phonemizer.long-vowel-without-vowel"});
    CHECK(run(bank, {note(0, 480, "ー")}).events.empty());
  }
}

TEST_CASE("ja-cv: '+' holds the previous phoneme at the new pitch", "[phonemizer][ja-cv]") {
  TempDir d;
  const auto bank = make_bank(d, kCvAliases);
  const auto r = run(bank, {note(0, 480, "か", 60), note(480, 480, "+", 64)});
  REQUIRE(r.events.size() == 2);
  CHECK(r.events[1].continuation);
  CHECK(r.events[1].alias == "- か");  // the same sample as the note it continues
  CHECK(r.events[1].symbol == "か");
  CHECK_FALSE(r.events[0].continuation);
  CHECK(r.events[1].start.value == 480);
  CHECK(r.events[0].midi_note == 60);
  CHECK(r.events[1].midi_note == 64);  // the held phoneme takes the new note's pitch
  CHECK(r.diagnostics.empty());
  CHECK(diag_codes(run(bank, {note(0, 480, "+")})) == V{"phonemizer.continuation-without-previous"});
  CHECK(diag_codes(run(bank, {note(0, 480, "か"), note(960, 480, "+")})) == V{"phonemizer.continuation-without-previous"});  // after a rest
}

TEST_CASE("ja-cv: manual pronunciation overrides the lyric", "[phonemizer][ja-cv]") {
  TempDir d;
  const auto bank = make_bank(d, kCvAliases);
  auto n = note(0, 480, "さ");
  n.phonetic_hint = "く";
  const auto r = run(bank, {n});
  CHECK(symbols(r) == V{"く"});
  CHECK(n.lyric == "さ");  // the lyric itself is untouched
  n.phonetic_hint = "";
  CHECK(run(bank, {n}).events.empty());  // an empty hint means silence, not "fall back to the lyric"
}

TEST_CASE("ja-cv: problems are reported, never fatal", "[phonemizer][ja-cv]") {
  TempDir d;
  const auto bank = make_bank(d, kCvAliases);
  SECTION("an empty lyric is silence, and the next note starts a phrase") {
    const auto r = run(bank, {note(0, 480, "か"), note(480, 480, ""), note(960, 480, "さ")});
    CHECK(aliases(r) == V{"- か", "- さ"});
    CHECK(diag_codes(r) == V{"phonemizer.empty-lyric"});
    CHECK(r.diagnostics[0].severity == PhonemeDiagnostic::Severity::Note);
  }
  SECTION("a missing alias keeps the event, unresolved, and says what was tried") {
    const auto r = run(bank, {note(0, 480, "ぬ"), note(480, 480, "か")});
    REQUIRE(r.events.size() == 2);
    CHECK_FALSE(r.events[0].resolved());
    CHECK(r.events[0].alias.empty());
    CHECK_FALSE(r.events[0].entry.has_value());
    CHECK(r.events[0].symbol == "ぬ");
    CHECK(r.events[1].resolved());
    REQUIRE(r.diagnostics.size() == 1);
    CHECK(r.diagnostics[0].code == "phonemizer.alias-not-found");
    CHECK(r.diagnostics[0].message.find("'- ぬ'") != std::string::npos);
    CHECK(r.diagnostics[0].message.find("'ヌ'") != std::string::npos);
    CHECK(r.diagnostics[0].note == r.events[0].note);
  }
  SECTION("each unresolved syllable is its own warning") {
    CHECK(diag_codes(run(bank, {note(0, 960, "ぬね")})) == V{"phonemizer.alias-not-found", "phonemizer.alias-not-found"});
  }
  SECTION("junk input does not crash") {
    CHECK_FALSE(run(bank, {note(0, 480, "\xFF\xFE")}).events.empty());
    CHECK_FALSE(run(bank, {note(0, 480, "重音")}).events.empty());
    CHECK(run(bank, {}).events.empty());
  }
}

TEST_CASE("ja-cv: prefix.map is applied by the voicebank", "[phonemizer][ja-cv]") {
  TempDir d;
  // C4 (60) gets the suffix "_hi"; D4 (62) points at an alias that does not exist.
  const auto bank = make_bank(d, {"か_hi", "- か_hi", "か", "さ"}, "C4\t\t_hi\nD4\t\t_missing\n");
  SECTION("a pitch with a mapping uses the mapped alias") {
    CHECK(aliases(run(bank, {note(0, 480, "か", 60)})) == V{"- か_hi"});
  }
  SECTION("an unmapped pitch uses the plain alias") {
    CHECK(aliases(run(bank, {note(0, 480, "か", 70)})) == V{"か"});
  }
  SECTION("a mapped alias that is missing falls back, and says so") {
    const auto r = run(bank, {note(0, 480, "さ", 62)});
    CHECK(aliases(r) == V{"さ"});
    CHECK(diag_codes(r) == V{"phonemizer.prefix-map-fallback"});
    CHECK(r.diagnostics[0].severity == PhonemeDiagnostic::Severity::Note);
  }
}

TEST_CASE("collect_notes flattens a track in absolute time", "[phonemizer]") {
  core::Track track;
  core::Part p1;
  p1.start = core::Ticks{0};
  core::Part p2;
  p2.start = core::Ticks{960};
  auto mk = [](std::int64_t start, std::string lyric, std::uint64_t id) {
    core::Note n;
    n.identity = core::EventIdentity::from_source(core::SyntaxNodeId{id});
    n.start = core::Ticks{start};
    n.duration = core::Ticks{480};
    n.midi_note = 64;
    n.lyric = std::move(lyric);
    return n;
  };
  p1.notes = {mk(0, "か", 1), mk(480, "さ", 2)};
  p2.notes = {mk(0, "く", 3)};
  p2.notes[0].phonetic_hint = "ら";
  track.parts = {p2, p1};  // out of order on purpose
  const auto in = collect_notes(track);
  REQUIRE(in.size() == 3);
  CHECK(in[0].lyric == "か");
  CHECK(in[1].start.value == 480);
  CHECK(in[2].start.value == 960);  // part start + note start
  CHECK(in[2].midi_note == 64);
  CHECK(in[2].phonetic_hint == "ら");
  CHECK(in[2].identity == p2.notes[0].identity);
}

TEST_CASE("a compiled song can be phonemized end to end", "[phonemizer]") {
  // The language layer is exercised in its own tests; this checks the hand-off.
  core::Project project;
  core::Track track;
  core::Part part;
  for (const char* l : {"か", "さ", "ん"}) {
    core::Note n;
    n.identity = core::EventIdentity::from_source(core::SyntaxNodeId{part.notes.size() + 1});
    n.start = core::Ticks{static_cast<std::int64_t>(part.notes.size()) * 480};
    n.duration = core::Ticks{480};
    n.lyric = l;
    part.notes.push_back(std::move(n));
  }
  track.parts.push_back(part);
  TempDir d;
  const auto bank = make_bank(d, kCvAliases);
  const auto r = make_phonemizer("ja-cv")->phonemize(collect_notes(track), bank);
  CHECK(aliases(r) == V{"- か", "さ", "ん"});
}

TEST_CASE("phonemizer registry", "[phonemizer]") {
  REQUIRE(make_phonemizer("ja-cv") != nullptr);
  CHECK(make_phonemizer("ja-cv")->id() == "ja-cv");
  CHECK(make_phonemizer("nope") == nullptr);
  CHECK(phonemizer_ids() == std::vector<std::string_view>{"ja-cv"});
}

TEST_CASE("ja-cv: invariants hold for arbitrary lyrics", "[phonemizer][ja-cv]") {
  TempDir d;
  const auto bank = make_bank(d, kCvAliases);
  std::uint64_t state = 0x1234ABCD5678EF01ULL;
  auto next = [&] {
    state = state * 6364136223846793005ULL + 1442695040888963407ULL;
    return static_cast<std::uint32_t>(state >> 33);
  };
  const std::vector<std::string> pieces = {"か", "さ", "く", "ら", "きゃ", "ん", "ー", "+", "ka", "sa", "n", "ぬ", "ア", "っ", "ゃ",
                                           " ", "x", "\xFF", "重", "", "ky", "kk"};
  for (int round = 0; round < 1500; ++round) {
    std::vector<NoteInput> notes;
    std::int64_t t = 0;
    const auto count = next() % 6;
    for (std::uint32_t i = 0; i < count; ++i) {
      std::string lyric;
      const auto parts = next() % 4;
      for (std::uint32_t j = 0; j < parts; ++j) lyric += pieces[next() % pieces.size()];
      const std::int64_t dur = 1 + next() % 960;
      notes.push_back(note(t + static_cast<std::int64_t>(next() % 2) * 100, dur, lyric, static_cast<int>(next() % 128)));
      t += dur;
    }
    INFO("round " << round);
    const auto r = run(bank, notes);
    for (const auto& e : r.events) {
      CHECK(e.duration.value >= 0);
      CHECK(e.resolved() == e.entry.has_value());
      if (e.entry) CHECK(bank.at(*e.entry).oto.alias == e.alias);
    }
    // Events of one note never leave the note's span and do not overlap each other.
    for (const auto& n : notes) {
      std::int64_t cursor = n.start.value;
      for (const auto& e : r.events) {
        if (!(e.note == n.identity)) continue;
        CHECK(e.start.value >= cursor);
        CHECK(e.start.value + e.duration.value <= n.start.value + n.duration.value);
        cursor = e.start.value + e.duration.value;
      }
    }
    for (const auto& dg : r.diagnostics) CHECK_FALSE(dg.code.empty());
  }
}

// Opt-in: needs the Kasane Teto bank installed locally (its license forbids redistribution, so it
// is never part of the repository). Set LVCE_TEST_VOICEBANK_TETO to the installed folder.
TEST_CASE("ja-cv: a real CV bank resolves the standard syllabary", "[phonemizer][ja-cv][real-bank]") {
  const char* env = std::getenv("LVCE_TEST_VOICEBANK_TETO");
  if (!env) SKIP("LVCE_TEST_VOICEBANK_TETO is not set");
  const auto bank = vb::load_voicebank(fs::path(std::u8string(reinterpret_cast<const char8_t*>(env))));
  REQUIRE(bank.has_value());
  const std::vector<std::string> syllabary = {
      "あ", "い", "う", "え", "お", "か", "き", "く", "け", "こ", "が", "ぎ", "ぐ", "げ", "ご", "さ", "し", "す", "せ", "そ",
      "ざ", "じ", "ず", "ぜ", "ぞ", "た", "ち", "つ", "て", "と", "だ", "で", "ど", "な", "に", "ぬ", "ね", "の", "は", "ひ",
      "ふ", "へ", "ほ", "ば", "び", "ぶ", "べ", "ぼ", "ぱ", "ぴ", "ぷ", "ぺ", "ぽ", "ま", "み", "む", "め", "も", "や", "ゆ",
      "よ", "ら", "り", "る", "れ", "ろ", "わ", "を", "ん", "きゃ", "きゅ", "きょ", "しゃ", "しゅ", "しょ", "ちゃ", "ちゅ", "ちょ",
      "にゃ", "にゅ", "にょ", "ひゃ", "ひゅ", "ひょ", "みゃ", "みゅ", "みょ", "りゃ", "りゅ", "りょ", "ぎゃ", "ぎゅ", "ぎょ",
      "じゃ", "じゅ", "じょ", "びゃ", "びゅ", "びょ", "ぴゃ", "ぴゅ", "ぴょ"};
  std::vector<NoteInput> notes;
  std::int64_t t = 0;
  for (const auto& s : syllabary) {  // a rest before each one, so every note is a phrase start
    notes.push_back(note(t, 240, s));
    t += 480;
  }
  const auto phrase = make_phonemizer("ja-cv")->phonemize(notes, *bank);
  CHECK(diag_codes(phrase).empty());
  for (const auto& e : phrase.events) {
    INFO("symbol " << e.symbol);
    CHECK(e.resolved());
  }
  notes.clear();
  t = 0;
  for (const auto& s : syllabary) {  // and again as one legato line
    notes.push_back(note(t, 480, s));
    t += 480;
  }
  const auto legato = make_phonemizer("ja-cv")->phonemize(notes, *bank);
  CHECK(diag_codes(legato).empty());
  // romaji and katakana give the same aliases as the kana they stand for
  const auto a = make_phonemizer("ja-cv")->phonemize(std::vector<NoteInput>{note(0, 480, "kya")}, *bank);
  const auto b = make_phonemizer("ja-cv")->phonemize(std::vector<NoteInput>{note(0, 480, "きゃ")}, *bank);
  const auto c = make_phonemizer("ja-cv")->phonemize(std::vector<NoteInput>{note(0, 480, "キャ")}, *bank);
  REQUIRE(a.events.size() == 1);
  CHECK(a.events[0].alias == b.events[0].alias);
  CHECK(c.events[0].resolved());
}

TEST_CASE("ja-cv: sokuon is a closure", "[phonemizer][ja-cv]") {
  TempDir d;
  const auto bank = make_bank(d, kCvAliases);
  SECTION("inside a lyric it is silent for its share of the note") {
    const auto r = run(bank, {note(0, 480, "かっさ")});
    CHECK(aliases(r) == V{"- か", "- さ"});
    REQUIRE(r.events.size() == 2);
    CHECK(r.events[0].duration.value == 160);
    CHECK(r.events[1].start.value == 320);
    CHECK(r.events[1].index == 2);
    CHECK(r.diagnostics.empty());
  }
  SECTION("opening a note, it cuts the previous one and the syllable stays on the beat") {
    for (const char* lyric : {"っさ", "ssa", "ッさ"}) {
      const auto r = run(bank, {note(0, 480, "か"), note(480, 480, lyric)});
      CHECK(aliases(r) == V{"- か", "- さ"});
      REQUIRE(r.events.size() == 2);
      CHECK(r.events[0].duration.value == 360);
      CHECK(r.events[1].start.value == 480);
      CHECK(r.events[1].duration.value == 480);
    }
  }
  SECTION("a short previous note keeps at least half") {
    const auto r = run(bank, {note(0, 120, "か"), note(120, 480, "っさ")});
    CHECK(r.events[0].duration.value == 60);
  }
  SECTION("after a rest there is nothing to cut") {
    const auto r = run(bank, {note(0, 480, "か"), note(960, 480, "っさ")});
    CHECK(r.events[0].duration.value == 480);
    CHECK(r.events[1].start.value == 960);
  }
  SECTION("a note of its own, or a final one, is silence and ends the phrase") {
    const auto r = run(bank, {note(0, 480, "か"), note(480, 480, "っ"), note(960, 480, "さ"), note(1440, 480, "あっ"),
                              note(1920, 480, "か")});
    CHECK(aliases(r) == V{"- か", "- さ", "あ", "- か"});
    CHECK(r.events[2].duration.value == 240);
    CHECK(r.diagnostics.empty());
  }
  SECTION("a bank with its own sample for it uses that") {
    TempDir d2;
    const auto with = make_bank(d2, {"か", "っ", "さ"});
    const auto r = run(with, {note(0, 480, "か"), note(480, 480, "っさ")});
    CHECK(aliases(r) == V{"か", "っ", "さ"});
    CHECK(r.events[0].duration.value == 480);
  }
}

TEST_CASE("ja-cv: VCV banks are sung with the previous vowel", "[phonemizer][ja-cv]") {
  TempDir d;
  const auto bank = make_bank(d, {"- あ", "- か", "a あ", "a か", "a ん", "n あ", "o あ", "a い"});
  const auto r = run(bank, {note(0, 480, "ka"), note(480, 480, "a"), note(960, 480, "ん"), note(1440, 480, "あ")});
  CHECK(aliases(r) == V{"- か", "a あ", "a ん", "n あ"});
  CHECK(r.diagnostics.empty());
  CHECK(aliases(run(bank, {note(0, 960, "かあい")})) == V{"- か", "a あ", "a い"});
  CHECK(aliases(run(bank, {note(0, 480, "か"), note(480, 480, "+")})) == V{"- か", "a あ"});
  CHECK(aliases(run(bank, {note(0, 480, "か"), note(480, 480, "ー")})) == V{"- か", "a あ"});
  // No transition from this vowel: the phrase-start alias is better than silence.
  CHECK(aliases(run(bank, {note(0, 480, "い"), note(480, 480, "か")})) == V{"", "- か"});
  CHECK(aliases(run(bank, {note(0, 480, "か"), note(960, 480, "あ")})) == V{"- か", "- あ"});  // after a rest
}
