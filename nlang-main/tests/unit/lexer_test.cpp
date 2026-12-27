// --==:: N Language. ::==--
// Module: N -> Tests -> Unit -> lexer_test

#include "nlang/common/diagnostics.h"
#include "nlang/common/literal.h"
#include "nlang/common/source.h"
#include "nlang/lexer/lexer.h"

#include <cstdio>
#include <string>
#include <vector>

namespace {

int g_failures = 0;

#define CHECK(condition)                                                                                               \
    do {                                                                                                               \
        if (!(condition)) {                                                                                            \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #condition);                         \
            ++g_failures;                                                                                              \
        }                                                                                                              \
    } while (0)

#define CHECK_EQ(actual, expected)                                                                                     \
    do {                                                                                                               \
        const auto actualValue = (actual);                                                                             \
        const auto expectedValue = (expected);                                                                         \
        if (!(actualValue == expectedValue)) {                                                                         \
            std::fprintf(stderr, "%s:%d: CHECK_EQ failed: %s != %s\n", __FILE__, __LINE__, #actual, #expected);        \
            ++g_failures;                                                                                              \
        }                                                                                                              \
    } while (0)

struct Fixture {
    nlang::SourceManager sources;
    nlang::Diagnostics diagnostics;
    nlang::SourceId id;
    std::vector<nlang::Token> tokens;

    explicit Fixture(std::string text) {
        id = sources.addFile("test.n", std::move(text));
        nlang::Lexer lexer(sources, id, diagnostics);
        tokens = lexer.tokenize();
    }

    std::vector<nlang::TokenKind> kinds() const {
        std::vector<nlang::TokenKind> result;
        result.reserve(tokens.size());
        for (const auto& token : tokens) {
            result.push_back(token.kind);
        }
        return result;
    }

    std::string text(const nlang::Token& token) const {
        return std::string(nlang::tokenText(sources.file(id), token));
    }
};

void testKeywordsAndIdentifiers() {
    Fixture f("dot var class stable unstable inline const object form namespace "
              "local oper private public return if else while for as break "
              "continue true false static instance later auto this save "
              "hello _world \xc3\xa9\xc3\xa9");

    using K = nlang::TokenKind;
    const std::vector<K> expected = {
        K::KwDot,      K::KwVar,  K::KwClass,     K::KwStable,   K::KwUnstable, K::KwInline,  K::KwConst,
        K::KwObject,   K::KwForm, K::KwNamespace, K::KwLocal,    K::KwOper,     K::KwPrivate, K::KwPublic,
        K::KwReturn,   K::KwIf,   K::KwElse,      K::KwWhile,    K::KwFor,      K::KwAs,      K::KwBreak,
        K::KwContinue, K::KwTrue, K::KwFalse,     K::KwStatic,   K::KwInstance, K::KwLater,   K::KwAuto,
        K::KwThis,     K::KwSave, K::Identifier,  K::Identifier, K::Identifier, K::EndOfFile,
    };
    CHECK_EQ(f.kinds(), expected);
    CHECK_EQ(f.text(f.tokens[2]), std::string("class"));
    CHECK_EQ(f.text(f.tokens[29]), std::string("save"));
    CHECK_EQ(f.text(f.tokens[32]), std::string("\xc3\xa9\xc3\xa9"));
    CHECK(!f.diagnostics.hasErrors());
}

void testNumbersAndRanges() {
    Fixture f("0 42 1_000 0xFF 0b1010 0o755 3.14 1.0e-9 2e10 0...10 1..2");
    using K = nlang::TokenKind;
    const std::vector<K> expected = {
        K::IntLiteral,   K::IntLiteral,   K::IntLiteral,   K::IntLiteral, K::IntLiteral, K::IntLiteral,
        K::FloatLiteral, K::FloatLiteral, K::FloatLiteral, K::IntLiteral, K::Ellipsis,   K::IntLiteral,
        K::IntLiteral,   K::DotDot,       K::IntLiteral,   K::EndOfFile,
    };
    CHECK_EQ(f.kinds(), expected);
    CHECK(!f.diagnostics.hasErrors());

    Fixture limits("0b102 0o78 18446744073709551615 0xFFFF_FFFF_FFFF_FFFF 18446744073709551616");
    CHECK_EQ(limits.diagnostics.errorCount(), std::size_t(3));
    CHECK_EQ(limits.tokens.size(), std::size_t(6));
    CHECK_EQ(limits.text(limits.tokens[0]), std::string("0b102"));
    CHECK_EQ(limits.text(limits.tokens[1]), std::string("0o78"));
}

void testPunctuation() {
    Fixture f("-> => :: ... .. . <<= << <= < >>= >> >= > && &= & || |= | "
              "+= ++ + -= -- - *= /= %= != ! == = @ ? ~ # \x01");
    using K = nlang::TokenKind;
    const std::vector<K> expected = {
        K::Arrow,         K::FatArrow,  K::ColonColon,  K::Ellipsis,   K::DotDot,     K::Dot,        K::ShlAssign,
        K::Shl,           K::Le,        K::Lt,          K::ShrAssign,  K::Shr,        K::Ge,         K::Gt,
        K::AndAnd,        K::AmpAssign, K::Amp,         K::OrOr,       K::PipeAssign, K::Pipe,       K::PlusAssign,
        K::PlusPlus,      K::Plus,      K::MinusAssign, K::MinusMinus, K::Minus,      K::StarAssign, K::SlashAssign,
        K::PercentAssign, K::Neq,       K::Bang,        K::Eq,         K::Assign,     K::At,         K::Question,
        K::Tilde,         K::Hash,      K::Invalid,     K::EndOfFile,
    };
    CHECK_EQ(f.kinds(), expected);
    CHECK_EQ(f.diagnostics.errorCount(), std::size_t(1));
}

void testStringsCharsAndEscapes() {
    Fixture f("\"hello\" 'a' \"\\n\\t\\x1b[0m\" '\\'' \"bad\\q\"");
    using K = nlang::TokenKind;
    CHECK_EQ(f.tokens[0].kind, K::StringLiteral);
    CHECK_EQ(f.tokens[1].kind, K::CharLiteral);
    CHECK_EQ(f.tokens[2].kind, K::StringLiteral);
    CHECK_EQ(f.tokens[3].kind, K::CharLiteral);
    CHECK_EQ(f.tokens[4].kind, K::StringLiteral);
    CHECK_EQ(f.diagnostics.errorCount(), std::size_t(1));
}

void testEscapeGrammar() {
    Fixture valid(R"n("\xA\x42\u{0}\u{10ffff}" '\u{42}' '\x1')n");
    CHECK(!valid.diagnostics.hasErrors());
    CHECK_EQ(nlang::decodeString(valid.text(valid.tokens.front())), std::string("\nB\0\xf4\x8f\xbf\xbf", 7));
    CHECK_EQ(nlang::decodeString(R"n("\u{41}\u{42F}\u{20ac}\u{1f600}")n"),
             std::string("A\xd0\xaf\xe2\x82\xac\xf0\x9f\x98\x80"));
    CHECK_EQ(nlang::decodeString(R"n("\a\b\t\n\v\f\r\"\'\\")n"), std::string("\a\b\t\n\v\f\r\"'\\"));
    for (const auto* invalid : {R"("\xZ")", R"('\x')", R"("\u")", R"('\u{}')", R"("\u{00")", R"("\u{d800}")",
                                R"('\u{dfff}')", R"("\u{110000}")", R"("\u{0000000}")"}) {
        Fixture f(invalid);
        CHECK_EQ(f.diagnostics.errorCount(), std::size_t(1));
        if (f.diagnostics.hasErrors()) {
            CHECK_EQ(nlang::formatErrorId(f.diagnostics.all().front()), std::string("Error [1:03:01]"));
        }
    }
    Fixture lineBreak("\"line\\\nnext");
    CHECK_EQ(lineBreak.diagnostics.errorCount(), std::size_t(2));
    CHECK_EQ(lineBreak.text(lineBreak.tokens[1]), std::string("next"));
}

void testTriviaAndBoundaries() {
    using K = nlang::TokenKind;
    Fixture f("var/- text // -/x = 0x_2A; a+++b; 1_.5");
    CHECK_EQ(f.kinds(), (std::vector<K>{K::KwVar, K::Identifier, K::Assign, K::IntLiteral, K::Semicolon,
                                        K::Identifier, K::PlusPlus, K::Plus, K::Identifier, K::Semicolon,
                                        K::FloatLiteral, K::EndOfFile}));
    CHECK(!f.diagnostics.hasErrors());
}

void testComments() {
    Fixture many(std::string(400, '\x01'));
    CHECK_EQ(many.diagnostics.errorCount(), std::size_t(256));
    CHECK_EQ(many.tokens.back().kind, nlang::TokenKind::EndOfFile);
    Fixture f("1 // line\n2 /- outer /- inner -/ still -/ 3");
    using K = nlang::TokenKind;
    CHECK_EQ(f.kinds(), (std::vector<K>{K::IntLiteral, K::IntLiteral, K::IntLiteral, K::EndOfFile}));
    CHECK(!f.diagnostics.hasErrors());
}

void testUnterminated() {
    Fixture f("\"abc\n/- open");
    CHECK_EQ(f.diagnostics.errorCount(), std::size_t(2));
    CHECK_EQ(f.diagnostics.all()[0].stage, nlang::Stage::Lexer);
}

void testLineCol() {
    nlang::SourceManager sources;
    const auto id = sources.addFile("x.n", "one\r\n\xc3\xa9\xc3\xa9\xc3\xa9\nthree");
    const auto first = sources.lineCol(id, 0);
    CHECK_EQ(first.line, 1u);
    CHECK_EQ(first.column, 1u);

    const auto second = sources.lineCol(id, 5);
    CHECK_EQ(second.line, 2u);
    CHECK_EQ(second.column, 1u);

    // Three two-byte characters advance the source column by three.
    const auto third = sources.lineCol(id, 5 + 6);
    CHECK_EQ(third.line, 2u);
    CHECK_EQ(third.column, 4u);

    const auto last = sources.lineCol(id, 12);
    CHECK_EQ(last.line, 3u);
    CHECK_EQ(last.column, 1u);

    CHECK_EQ(std::string(sources.lineText(id, 1)), std::string("one"));
    CHECK_EQ(std::string(sources.lineText(id, 2)), std::string("\xc3\xa9\xc3\xa9\xc3\xa9"));
}

void testBomAndTokenText() {
    nlang::SourceManager sources;
    const auto id = sources.addFile("bom.n", "\xEF\xBB\xBFvar x;");
    nlang::Diagnostics diagnostics;
    nlang::Lexer lexer(sources, id, diagnostics);
    const auto tokens = lexer.tokenize();
    CHECK_EQ(tokens.size(), std::size_t(4));
    CHECK_EQ(tokens[0].kind, nlang::TokenKind::KwVar);
    CHECK_EQ(std::string(nlang::tokenText(sources.file(id), tokens[1])), std::string("x"));
    CHECK(!diagnostics.hasErrors());
}

} // namespace

int main() {
    testKeywordsAndIdentifiers();
    testNumbersAndRanges();
    testPunctuation();
    testStringsCharsAndEscapes();
    testEscapeGrammar();
    testTriviaAndBoundaries();
    testComments();
    testUnterminated();
    testLineCol();
    testBomAndTokenText();

    if (g_failures == 0) {
        std::printf("All lexer tests passed\n");
        return 0;
    }

    std::fprintf(stderr, "%d check(s) failed\n", g_failures);
    return 1;
}
