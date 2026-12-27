// --==:: N Language. ::==--
// Module: N -> Compiler -> Core -> Parser

#include "nlang/parser/parser.h"
#include "nlang/common/literal.h"

#include <algorithm>
#include <cstdlib>
#include <limits>
#include <string>
#include <utility>

namespace nlang {
namespace {

struct NestingLimit {
    Token token;
};

bool isAssignmentOperator(TokenKind kind) {
    switch (kind) {
    case TokenKind::Assign:
    case TokenKind::PlusAssign:
    case TokenKind::MinusAssign:
    case TokenKind::StarAssign:
    case TokenKind::SlashAssign:
    case TokenKind::PercentAssign:
    case TokenKind::AmpAssign:
    case TokenKind::PipeAssign:
    case TokenKind::CaretAssign:
    case TokenKind::ShlAssign:
    case TokenKind::ShrAssign:
        return true;
    default:
        return false;
    }
}

bool isDeclStart(TokenKind kind) {
    switch (kind) {
    case TokenKind::KwDot:
    case TokenKind::KwVar:
    case TokenKind::KwClass:
    case TokenKind::KwObject:
    case TokenKind::KwForm:
    case TokenKind::KwNamespace:
    case TokenKind::KwOper:
    case TokenKind::KwStable:
    case TokenKind::KwUnstable:
    case TokenKind::KwInline:
    case TokenKind::KwConst:
    case TokenKind::KwLocal:
    case TokenKind::KwStatic:
    case TokenKind::KwPrivate:
    case TokenKind::KwPublic:
    case TokenKind::At:
        return true;
    default:
        return false;
    }
}

bool isVisibility(TokenKind kind) {
    return kind == TokenKind::KwPrivate || kind == TokenKind::KwPublic;
}

bool isRangeComparison(TokenKind kind) {
    return kind == TokenKind::Lt || kind == TokenKind::Le || kind == TokenKind::Gt || kind == TokenKind::Ge;
}

} // namespace

// Recursive calls grow the parser stack. A long left-associative chain also
// grows the eventual tree even though it is parsed in a loop. Bound both.
class Parser::Nesting {
public:
    explicit Nesting(Parser& parser)
        : parser_(parser), parent_(parser.nesting_), level_((parent_ ? parent_->level_ : parser.initialDepth_) + 1),
          deepest_(level_) {
        check();
        parser_.nesting_ = this;
    }

    ~Nesting() {
        parser_.nesting_ = parent_;
        if (parent_) {
            parent_->deepest_ = std::max(parent_->deepest_, deepest_);
        }
    }

    void wrap() {
        ++deepest_;
        check();
    }

    unsigned level() const {
        return level_;
    }

private:
    void check() const {
        if (deepest_ > 128) {
            throw NestingLimit{parser_.current()};
        }
    }

    Parser& parser_;
    Nesting* parent_;
    unsigned level_;
    unsigned deepest_;
};

Parser::Parser(const SourceManager& sources, SourceId source, std::vector<Token> tokens, Diagnostics& diagnostics)
    : sources_(sources), source_(source), tokens_(std::move(tokens)), diagnostics_(diagnostics),
      errorsAtStart_(diagnostics.errorCount()) {
    if (tokens_.empty() || tokens_.back().kind != TokenKind::EndOfFile) {
        const auto end = static_cast<std::uint32_t>(sources_.file(source_).content.size());
        tokens_.push_back(Token{TokenKind::EndOfFile, end, 0});
    }
}

const Token& Parser::current() const {
    return tokens_[std::min(pos_, tokens_.size() - 1)];
}

const Token& Parser::peek(std::size_t ahead) const {
    return tokens_[std::min(pos_ + ahead, tokens_.size() - 1)];
}

bool Parser::at(TokenKind kind) const {
    return current().kind == kind;
}

bool Parser::atEnd() const {
    return at(TokenKind::EndOfFile);
}

bool Parser::match(TokenKind kind) {
    if (!at(kind)) {
        return false;
    }
    ++pos_;
    return true;
}

const Token& Parser::expect(TokenKind kind, const char* what) {
    if (at(kind)) {
        return tokens_[pos_++];
    }
    error(current(), 1, 1, std::string("expected ") + what + ", got '" + tokenKindName(current().kind) + "'");
    return current();
}

SourceSpan Parser::spanOf(const Token& token) const {
    return SourceSpan{source_, token.offset, token.length};
}

SourceSpan Parser::spanFrom(const Token& begin, const Token& end) const {
    const std::uint32_t start = begin.offset;
    const std::uint32_t finish = std::max(begin.offset + begin.length, end.offset + end.length);
    return SourceSpan{source_, start, finish - start};
}

std::string Parser::textOf(const Token& token) const {
    return std::string(tokenText(sources_.file(source_), token));
}

void Parser::error(const Token& token, std::uint32_t section, std::uint32_t code, std::string message) {
    diagnostics_.error(Stage::Parser, section, code, std::move(message), spanOf(token));
}

void Parser::synchronize() {
    while (!atEnd()) {
        if (match(TokenKind::Semicolon)) {
            return;
        }
        if (at(TokenKind::RBrace)) {
            return;
        }
        if (isDeclStart(current().kind) || atTemplateDeclaration()) {
            return;
        }
        ++pos_;
    }
}

Module Parser::parseModule() try {
    Module module;
    while (!atEnd()) {
        if (at(TokenKind::RBrace)) {
            error(current(), 2, 1, "unexpected '}'");
            ++pos_;
            continue;
        }

        const std::size_t before = pos_;
        DeclPtr decl = parseDecl();
        if (decl) {
            module.decls.push_back(std::move(decl));
        } else {
            synchronize();
            // Recovery must always make progress or the parser spins.
            if (pos_ == before) {
                error(current(), 2, 5, "parser made no progress; skipping token");
                ++pos_;
            }
        }
    }
    return module;
} catch (const NestingLimit& limit) {
    error(limit.token, 2, 7, "syntax nesting exceeds 128 levels");
    pos_ = tokens_.size() - 1;
    return {};
}

DeclPtr Parser::parseDecl() {
    Nesting nesting(*this);
    const Token begin = current();

    std::vector<Decorator> decorators;
    if (at(TokenKind::Dollar)) {
        decorators = parseDecorators();
    }

    std::vector<std::string> attributes;
    std::vector<std::string> templateParams;
    bool hasTemplatePrefix = false;
    std::string visibility;
    while (true) {
        if (isVisibility(current().kind) && peek(1).kind == TokenKind::LBrace) {
            break; // class visibility block, handled by parseClassMembers
        }
        if (at(TokenKind::KwStable) || at(TokenKind::KwUnstable) || at(TokenKind::KwInline) || at(TokenKind::KwConst) ||
            at(TokenKind::KwLocal) || at(TokenKind::KwStatic)) {
            attributes.push_back(textOf(current()));
            ++pos_;
            continue;
        }
        if (isVisibility(current().kind)) {
            visibility = textOf(current());
            ++pos_;
            continue;
        }
        if (!hasTemplatePrefix && atTemplateDeclaration()) {
            hasTemplatePrefix = true;
            templateParams = parseTemplateParams();
            continue;
        }
        break;
    }

    if (hasTemplatePrefix && !at(TokenKind::KwDot) && !at(TokenKind::KwClass) && !at(TokenKind::KwForm) &&
        !at(TokenKind::KwObject)) {
        error(current(), 6, 2, "expected a function, class, object or form after template parameters");
        return nullptr;
    }

    DeclPtr decl;
    if (at(TokenKind::At)) {
        decl = parseCompilerCall();
    } else if (match(TokenKind::KwDot)) {
        decl = parseFunction(false);
    } else if (match(TokenKind::KwOper)) {
        decl = parseFunction(true);
    } else if (match(TokenKind::KwVar)) {
        decl = parseVarDecl();
    } else if (match(TokenKind::KwClass)) {
        decl = parseClassOrObject(DeclKind::Class);
    } else if (match(TokenKind::KwObject)) {
        decl = parseClassOrObject(DeclKind::Object);
    } else if (match(TokenKind::KwForm)) {
        decl = parseForm();
    } else if (match(TokenKind::KwNamespace)) {
        decl = parseNamespace();
    } else {
        error(current(), 2, 2, "expected a declaration, got '" + std::string(tokenKindName(current().kind)) + "'");
        return nullptr;
    }

    if (decl) {
        if (hasTemplatePrefix) {
            decl->templateParams = std::move(templateParams);
            decl->span = spanFrom(begin, tokens_[pos_ - 1]);
        }
        if (decl->attributes.empty()) {
            decl->attributes = std::move(attributes);
        }
        if (decl->visibility.empty()) {
            decl->visibility = std::move(visibility);
        }
        for (auto& decorator : decorators) {
            decl->decorators.push_back(std::move(decorator));
        }
        if (decl->span.length == 0) {
            decl->span = spanOf(begin);
        }
    }
    return decl;
}

bool Parser::atTemplateDeclaration() const {
    return at(TokenKind::Identifier) && peek(1).kind == TokenKind::Lt && textOf(current()) == "template";
}

std::vector<std::string> Parser::parseTemplateParams() {
    pos_ += 2; // 'template' '<'
    std::vector<std::string> params;
    do {
        if (!at(TokenKind::Identifier)) {
            error(current(), 6, 1, "expected a template type parameter name");
            break;
        }
        const Token name = current();
        ++pos_;
        const std::string spelling = textOf(name);
        if (std::find(params.begin(), params.end(), spelling) != params.end()) {
            error(name, 6, 1, "duplicate template type parameter '" + spelling + "'");
        }
        params.push_back(spelling);
    } while (match(TokenKind::Comma));
    expect(TokenKind::Gt, "'>' after template parameters");
    return params;
}

DeclPtr Parser::parseVarDecl() {
    const Token begin = tokens_[pos_ - 1];
    auto decl = std::make_unique<Decl>();
    decl->kind = DeclKind::Var;
    decl->span = spanOf(begin);

    if (at(TokenKind::LBrace)) {
        return parseVarBlock(begin);
    }

    while (!atEnd()) {
        if (at(TokenKind::KwVar)) {
            break; // caller handles form-like comma separated members
        }

        VarItem item;
        item.span = spanOf(current());

        if (match(TokenKind::LBracket)) {
            while (!atEnd() && !at(TokenKind::RBracket)) {
                const Token& name = expect(TokenKind::Identifier, "variable name");
                item.names.push_back(textOf(name));
                if (!match(TokenKind::Comma)) {
                    break;
                }
            }
            expect(TokenKind::RBracket, "']'");
        } else {
            const Token& name = expect(TokenKind::Identifier, "variable name");
            item.names.push_back(textOf(name));
        }

        if (match(TokenKind::Colon) || match(TokenKind::Arrow)) {
            item.type = parseType();
        }
        if (match(TokenKind::Assign)) {
            item.init = parseExpression();
        }

        if (item.type || item.init || !item.names.empty()) {
            decl->vars.push_back(std::move(item));
        }

        if (!match(TokenKind::Comma)) {
            break;
        }
    }

    match(TokenKind::Semicolon);
    return decl;
}

DeclPtr Parser::parseVarBlock(const Token& begin) {
    auto decl = std::make_unique<Decl>();
    decl->kind = DeclKind::VarBlock;
    decl->span = spanOf(begin);

    expect(TokenKind::LBrace, "'{'");

    while (!atEnd() && !at(TokenKind::RBrace)) {
        VarItem item;
        item.span = spanOf(current());

        const Token& name = expect(TokenKind::Identifier, "name");
        item.names.push_back(textOf(name));

        if (match(TokenKind::Colon) || match(TokenKind::Arrow)) {
            item.type = parseType();
        }
        if (match(TokenKind::Assign)) {
            item.init = parseExpression();
        }

        decl->vars.push_back(std::move(item));

        if (!match(TokenKind::Comma) && !match(TokenKind::Semicolon)) {
            break;
        }
    }

    expect(TokenKind::RBrace, "'}'");
    match(TokenKind::Semicolon);
    return decl;
}

DeclPtr Parser::parseFunction(bool isOper) {
    const Token begin = tokens_[pos_ - 1];
    auto decl = std::make_unique<Decl>();
    decl->kind = isOper ? DeclKind::Oper : DeclKind::Function;
    decl->span = spanOf(begin);

    if (isOper && (at(TokenKind::LParen) || at(TokenKind::LBracket))) {
        parseOperSignature(*decl);
        return decl;
    }

    const Token& name = expect(TokenKind::Identifier, "function name");
    decl->name = textOf(name);

    while (!atEnd()) {
        FunctionVariant variant;
        variant.span = spanOf(current());
        variant.params = parseParams();
        variant.ret = parseReturnClause();
        parseContracts(variant);

        if (at(TokenKind::LBrace)) {
            variant.body = parseBlock();
            variant.hasBody = true;
        } else {
            variant.body.clear();
        }
        if (match(TokenKind::Hash) && at(TokenKind::LBrace)) {
            variant.defaultBody = parseBlock();
        }
        decl->variants.push_back(std::move(variant));

        if (at(TokenKind::LParen)) {
            continue;
        }
        break;
    }

    match(TokenKind::Semicolon);
    return decl;
}

static std::string trimCopy(std::string s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r' || s.front() == '\n')) {
        s.erase(s.begin());
    }
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r' || s.back() == '\n')) {
        s.pop_back();
    }
    return s;
}

void Parser::parseOperSignature(Decl& decl) {
    // Preserve the signature text for the custom operator pattern parser.
    const std::size_t start = pos_;
    int parens = 0;
    int brackets = 0;

    while (!atEnd()) {
        if (parens == 0 && brackets == 0 && at(TokenKind::LBrace)) {
            break;
        }
        if (at(TokenKind::LParen)) {
            ++parens;
        } else if (at(TokenKind::RParen)) {
            --parens;
        } else if (at(TokenKind::LBracket)) {
            ++brackets;
        } else if (at(TokenKind::RBracket)) {
            --brackets;
        }
        ++pos_;
    }

    const Token& open = current();
    if (start < pos_) {
        const Token& first = tokens_[start];
        const std::uint32_t offset = first.offset;
        const std::uint32_t endOffset = open.offset;
        decl.signature = sources_.file(source_).content.substr(offset, endOffset - offset);
        decl.signature = trimCopy(decl.signature);
    }

    FunctionVariant variant;
    variant.span = spanOf(open);

    auto parseTypeFromString = [&](const std::string& t) -> TypePtr {
        auto type = std::make_unique<TypeNode>();
        type->kind = AstTypeKind::Named;
        type->span = spanOf(open);
        std::string name = trimCopy(t);
        bool ptr = false;
        if (!name.empty() && name.back() == '*') {
            ptr = true;
            name.pop_back();
            name = trimCopy(name);
        }
        type->name = {name.empty() ? std::string("auto") : name};
        if (ptr) {
            auto wrap = std::make_unique<TypeNode>();
            wrap->kind = AstTypeKind::Pointer;
            wrap->span = spanOf(open);
            wrap->element = std::move(type);
            return wrap;
        }
        return type;
    };

    auto parseParamFromString = [&](const std::string& s) -> Param {
        Param p;
        p.span = spanOf(open);
        std::string x = trimCopy(s);
        if (x == "this") {
            p.isThis = true;
            p.name = "this";
            return p;
        }
        // Accept both `name: type` and `type name`.
        auto colon = x.find(':');
        if (colon != std::string::npos) {
            p.name = trimCopy(x.substr(0, colon));
            p.type = parseTypeFromString(x.substr(colon + 1));
            return p;
        }
        auto sp = x.find_last_of(" \t");
        if (sp != std::string::npos) {
            p.type = parseTypeFromString(x.substr(0, sp));
            p.name = trimCopy(x.substr(sp + 1));
        } else {
            p.type = parseTypeFromString(x);
        }
        return p;
    };

    std::string sig = decl.signature;
    std::string retPart;
    // Only a top-level `->` or `:` introduces the return type.
    {
        int dParen = 0, dBrack = 0;
        for (std::size_t i = 0; i + 1 < sig.size(); ++i) {
            const char c = sig[i];
            if (c == '(') {
                dParen++;
            } else if (c == ')') {
                dParen--;
            } else if (c == '[') {
                dBrack++;
            } else if (c == ']') {
                dBrack--;
            }
            if (dParen == 0 && dBrack == 0) {
                if (c == '-' && sig[i + 1] == '>') {
                    retPart = trimCopy(sig.substr(i + 2));
                    sig = trimCopy(sig.substr(0, i));
                    break;
                }
                if (c == ':' && (i + 1 >= sig.size() || sig[i + 1] != ':')) {
                    retPart = trimCopy(sig.substr(i + 1));
                    sig = trimCopy(sig.substr(0, i));
                    break;
                }
            }
        }
    }
    if (!retPart.empty()) {
        ReturnClause rc;
        rc.span = spanOf(open);
        rc.types.push_back(parseTypeFromString(retPart));
        variant.ret = std::move(rc);
    }

    if (!sig.empty()) {
        // Index operator: [(index: usize)] or [(index: [usize])]
        if (sig.front() == '[') {
            auto rb = sig.find(']');
            if (rb != std::string::npos) {
                std::string inside = sig.substr(1, rb - 1);
                if (!inside.empty() && inside.front() == '(' && inside.back() == ')') {
                    inside = inside.substr(1, inside.size() - 2);
                }
                decl.operSymbol = "[]";
                decl.name = "__oper_index";
                variant.params.push_back(parseParamFromString("this"));
                variant.params.push_back(parseParamFromString(inside));
            }
        } else if (sig.front() == '(') {
            // Binary/unary: (this) OP (rhs)
            int depth = 0;
            std::size_t close = std::string::npos;
            for (std::size_t i = 0; i < sig.size(); ++i) {
                if (sig[i] == '(') {
                    depth++;
                } else if (sig[i] == ')') {
                    depth--;
                    if (depth == 0) {
                        close = i;
                        break;
                    }
                }
            }
            if (close != std::string::npos) {
                std::string left = sig.substr(1, close - 1);
                std::size_t rightOpen = sig.find('(', close + 1);
                std::size_t rightClose = sig.rfind(')');
                std::string op;
                if (rightOpen != std::string::npos && rightOpen > close) {
                    op = trimCopy(sig.substr(close + 1, rightOpen - (close + 1)));
                    std::string right =
                        sig.substr(rightOpen + 1, rightClose > rightOpen ? (rightClose - rightOpen - 1) : 0);
                    decl.operSymbol = op;
                    decl.name = "__oper__" + op;
                    if (!trimCopy(left).empty()) {
                        variant.params.push_back(parseParamFromString(left));
                    }
                    if (!trimCopy(right).empty()) {
                        variant.params.push_back(parseParamFromString(right));
                    }
                } else {
                    // prefix/postfix form: op (this)
                    op = trimCopy(sig.substr(close + 1));
                    decl.operSymbol = op;
                    decl.name = "__oper__" + op;
                    if (!trimCopy(left).empty()) {
                        variant.params.push_back(parseParamFromString(left));
                    }
                }
            }
        }
    }

    if (at(TokenKind::LBrace)) {
        variant.body = parseBlock();
        variant.hasBody = true;
    }
    decl.variants.push_back(std::move(variant));
    match(TokenKind::Semicolon);
}

DeclPtr Parser::parseClassOrObject(DeclKind kind) {
    const Token begin = tokens_[pos_ - 1];
    auto decl = std::make_unique<Decl>();
    decl->kind = kind;
    decl->span = spanOf(begin);

    const Token& name = expect(TokenKind::Identifier, "type name");
    decl->name = textOf(name);

    if (match(TokenKind::At)) {
        const Token& base = expect(TokenKind::Identifier, "base type");
        decl->baseName = textOf(base);
    }

    if (match(TokenKind::LBrace)) {
        decl->members = parseClassMembers(decl->visibility);
        expect(TokenKind::RBrace, "'}'");
    }

    match(TokenKind::Semicolon);
    return decl;
}

std::vector<DeclPtr> Parser::parseClassMembers(const std::string& visibility) {
    Nesting nesting(*this);
    std::vector<DeclPtr> members;

    while (!atEnd() && !at(TokenKind::RBrace)) {
        const std::size_t before = pos_;
        if (isVisibility(current().kind) && peek(1).kind == TokenKind::LBrace) {
            const std::string innerVisibility = textOf(current());
            ++pos_;
            expect(TokenKind::LBrace, "'{'");
            auto inner = parseClassMembers(innerVisibility);
            expect(TokenKind::RBrace, "'}'");
            for (auto& member : inner) {
                members.push_back(std::move(member));
            }
            match(TokenKind::Semicolon);
        } else {
            DeclPtr decl = parseDecl();
            if (!decl) {
                synchronize();
            } else {
                if (decl->visibility.empty()) {
                    decl->visibility = visibility;
                }
                members.push_back(std::move(decl));
            }
        }
        if (pos_ == before) {
            error(current(), 2, 5, "parser made no progress; skipping token");
            ++pos_;
        }
    }

    return members;
}

DeclPtr Parser::parseForm() {
    const Token begin = tokens_[pos_ - 1];
    auto decl = std::make_unique<Decl>();
    decl->kind = DeclKind::Form;
    decl->span = spanOf(begin);

    const Token& name = expect(TokenKind::Identifier, "form name");
    decl->name = textOf(name);
    expect(TokenKind::LBrace, "'{'");

    while (!atEnd() && !at(TokenKind::RBrace)) {
        const std::size_t before = pos_;
        if (match(TokenKind::KwVar)) {
            DeclPtr field = parseVarDecl();
            decl->members.push_back(std::move(field));
        } else {
            DeclPtr member = parseDecl();
            if (member) {
                decl->members.push_back(std::move(member));
            } else {
                synchronize();
            }
        }
        match(TokenKind::Comma);
        match(TokenKind::Semicolon);
        if (pos_ == before) {
            error(current(), 2, 5, "parser made no progress; skipping token");
            ++pos_;
        }
    }

    expect(TokenKind::RBrace, "'}'");
    match(TokenKind::Semicolon);
    return decl;
}

DeclPtr Parser::parseNamespace() {
    const Token begin = tokens_[pos_ - 1];
    auto decl = std::make_unique<Decl>();
    decl->kind = DeclKind::Namespace;
    decl->span = spanOf(begin);

    const Token& name = expect(TokenKind::Identifier, "namespace name");
    decl->name = textOf(name);

    if (match(TokenKind::LBrace)) {
        decl->members = parseDeclBody(TokenKind::RBrace);
        expect(TokenKind::RBrace, "'}'");
    }

    match(TokenKind::Semicolon);
    return decl;
}

std::vector<DeclPtr> Parser::parseDeclBody(TokenKind terminator) {
    std::vector<DeclPtr> members;
    while (!atEnd() && !at(terminator)) {
        const std::size_t before = pos_;
        DeclPtr decl = parseDecl();
        if (decl) {
            members.push_back(std::move(decl));
        } else {
            synchronize();
            if (pos_ == before) {
                error(current(), 2, 5, "parser made no progress; skipping token");
                ++pos_;
            }
        }
    }
    return members;
}

DeclPtr Parser::parseCompilerCall() {
    const Token atToken = expect(TokenKind::At, "'@'");
    auto decl = std::make_unique<Decl>();
    decl->kind = DeclKind::CompilerCall;
    decl->span = spanOf(atToken);
    decl->critical = match(TokenKind::Bang);

    const Token& name = expect(TokenKind::Identifier, "compiler function name");
    decl->name = textOf(name);

    if (decl->name == "extern") {
        decl->kind = DeclKind::Extern;
        if (match(TokenKind::LParen)) {
            const Token& library = expect(TokenKind::StringLiteral, "library name");
            decl->library = decodeString(textOf(library));
            constexpr std::string_view allowed = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_.+-";
            if (decl->library.empty() || decl->library.find_first_not_of(allowed) != std::string::npos) {
                error(library, 2, 8, "expected a library name containing only letters, digits, '_', '.', '+' or '-'");
            }
            expect(TokenKind::RParen, "')'");
        }
        if (match(TokenKind::LBrace)) {
            decl->members = parseDeclBody(TokenKind::RBrace);
            expect(TokenKind::RBrace, "'}'");
        } else {
            error(current(), 2, 3, "expected '{' after @extern");
        }
        match(TokenKind::Semicolon);
        return decl;
    }

    if (decl->name == "def") {
        decl->args.push_back(parsePrimary());
        if (match(TokenKind::Colon) || match(TokenKind::Arrow)) {
            decl->type = parseType();
        }
        if (match(TokenKind::Assign)) {
            decl->value = parseExpression();
        }
        // `@def x: int = 0 in { ... };` scopes the definition to the block.
        if (match(TokenKind::KwIn)) {
            if (match(TokenKind::LBrace)) {
                decl->members = parseDeclBody(TokenKind::RBrace);
                expect(TokenKind::RBrace, "'}'");
            } else {
                error(current(), 2, 3, "expected '{' after 'in'");
            }
        }
        match(TokenKind::Semicolon);
        return decl;
    }

    if (match(TokenKind::LParen)) {
        if (!at(TokenKind::RParen)) {
            while (!atEnd()) {
                decl->args.push_back(parseExpression());
                if (!match(TokenKind::Comma)) {
                    break;
                }
            }
        }
        expect(TokenKind::RParen, "')'");
    }

    if (match(TokenKind::Assign)) {
        decl->value = parseExpression();
    }

    if (decl->name == "export" && !at(TokenKind::LBrace)) {
        error(current(), 2, 3, "expected '{' after @export");
    }
    if (match(TokenKind::LBrace)) {
        while (!atEnd() && !at(TokenKind::RBrace)) {
            const std::size_t before = pos_;
            StmtPtr stmt = parseStatement();
            if (stmt) {
                decl->stmts.push_back(std::move(stmt));
            }
            if (pos_ == before) {
                error(current(), 2, 5, "parser made no progress; skipping token");
                ++pos_;
            }
        }
        expect(TokenKind::RBrace, "'}'");
    }

    match(TokenKind::Semicolon);
    return decl;
}

TypePtr Parser::parseType(bool inCast) {
    Nesting nesting(*this);
    TypePtr type = parseTypePrimary(inCast);
    if (!type) {
        type = std::make_unique<TypeNode>();
        type->span = spanOf(current());
    }
    return parseTypeSuffix(std::move(type));
}

TypePtr Parser::parseTypePrimary(bool inCast) {
    auto type = std::make_unique<TypeNode>();
    type->span = spanOf(current());

    if (at(TokenKind::KwAuto) || at(TokenKind::KwLater)) {
        type->kind = AstTypeKind::Named;
        type->name.push_back(textOf(current()));
        ++pos_;
        return type;
    }

    if (match(TokenKind::KwSave)) {
        Nesting nesting(*this);
        return parseTypePrimary(inCast);
    }

    if (match(TokenKind::KwInstance)) {
        expect(TokenKind::At, "'@'");
        Nesting nesting(*this);
        return parseTypePrimary(inCast);
    }

    if (at(TokenKind::Identifier)) {
        type->kind = AstTypeKind::Named;
        type->name.push_back(textOf(current()));
        ++pos_;
        while (match(TokenKind::ColonColon)) {
            const Token& part = expect(TokenKind::Identifier, "type name");
            type->name.push_back(textOf(part));
        }
        if (at(TokenKind::Lt) && (!inCast || findAdjacentTypeArgumentEnd())) {
            type->typeArgs = parseTypeArguments();
        }
        return type;
    }

    if (match(TokenKind::LBracket)) {
        type->kind = AstTypeKind::Bracket;
        type->element = parseType();
        expect(TokenKind::RBracket, "']'");
        return type;
    }

    if (match(TokenKind::LBrace)) {
        type->kind = AstTypeKind::Union;
        while (!atEnd() && !at(TokenKind::RBrace)) {
            const Token& field = expect(TokenKind::Identifier, "union field");
            expect(TokenKind::Colon, "':'");
            type->fields.emplace_back(textOf(field), parseType());
            if (!match(TokenKind::Pipe)) {
                break;
            }
        }
        expect(TokenKind::RBrace, "'}'");
        return type;
    }

    if (match(TokenKind::LParen)) {
        TypePtr inner = parseType();
        expect(TokenKind::RParen, "')'");
        return inner;
    }

    error(current(), 3, 1, "expected a type");
    ++pos_;
    type->kind = AstTypeKind::Named;
    type->name.push_back("<error>");
    return type;
}

bool Parser::matchTemplateClose() {
    if (match(TokenKind::Gt)) {
        return true;
    }

    // Split the current token in place so an outer template or assignment
    // parser can consume its remainder. Other tokens keep their indices.
    TokenKind remainder;
    switch (current().kind) {
    case TokenKind::Shr:
        remainder = TokenKind::Gt;
        break;
    case TokenKind::ShrAssign:
        remainder = TokenKind::Ge;
        break;
    case TokenKind::Ge:
        remainder = TokenKind::Assign;
        break;
    default:
        return false;
    }
    Token& token = tokens_[pos_];
    token.kind = remainder;
    ++token.offset;
    --token.length;
    return true;
}

std::vector<TypePtr> Parser::parseTypeArguments() {
    expect(TokenKind::Lt, "'<'");
    std::vector<TypePtr> args;
    do {
        const Token argumentStart = current();
        if (matchTemplateClose()) {
            error(argumentStart, 6, 3, "expected a template type argument");
            return args;
        }
        if (atEnd() || at(TokenKind::Semicolon) || at(TokenKind::RBrace)) {
            break;
        }
        args.push_back(parseType());
    } while (match(TokenKind::Comma));
    if (!matchTemplateClose()) {
        expect(TokenKind::Gt, "'>' after template arguments");
    }
    return args;
}

std::optional<std::size_t> Parser::findAdjacentTypeArgumentEnd() const {
    if (!at(TokenKind::Lt) || pos_ == 0) {
        return std::nullopt;
    }
    const Token& previous = tokens_[pos_ - 1];
    if (previous.offset + previous.length != current().offset) {
        return std::nullopt;
    }

    // A call requires '<' directly after its name. Search ahead without
    // consuming comparison or shift tokens unless the type-list shape fits.
    std::vector<TokenKind> closingDelimiters;
    int angles = 1;
    for (std::size_t index = pos_ + 1; index < tokens_.size(); ++index) {
        const TokenKind kind = tokens_[index].kind;
        switch (kind) {
        case TokenKind::LParen:
            closingDelimiters.push_back(TokenKind::RParen);
            continue;
        case TokenKind::LBracket:
            closingDelimiters.push_back(TokenKind::RBracket);
            continue;
        case TokenKind::LBrace:
            closingDelimiters.push_back(TokenKind::RBrace);
            continue;
        case TokenKind::RParen:
        case TokenKind::RBracket:
        case TokenKind::RBrace:
            if (closingDelimiters.empty() || closingDelimiters.back() != kind) {
                return std::nullopt;
            }
            closingDelimiters.pop_back();
            continue;
        case TokenKind::Semicolon:
        case TokenKind::EndOfFile:
            return std::nullopt;
        default:
            break;
        }
        if (!closingDelimiters.empty()) {
            continue;
        }

        switch (kind) {
        case TokenKind::Lt:
            ++angles;
            break;
        case TokenKind::Gt:
        case TokenKind::Shr:
            angles -= kind == TokenKind::Shr ? 2 : 1;
            if (angles == 0) {
                // A shape like a<b*c>(d) can still be an ordinary comparison.
                std::vector<Token> candidate(tokens_.begin() + pos_, tokens_.begin() + index + 1);
                const Token& close = tokens_[index];
                candidate.push_back(Token{TokenKind::EndOfFile, close.offset + close.length, 0});
                Diagnostics speculativeDiagnostics;
                Parser trial(sources_, source_, std::move(candidate), speculativeDiagnostics);
                trial.initialDepth_ = nesting_ ? nesting_->level() : initialDepth_;
                trial.parseTypeArguments();
                return trial.ok() && trial.atEnd() ? std::optional{index + 1} : std::nullopt;
            }
            if (angles < 0) {
                return std::nullopt;
            }
            break;
        case TokenKind::Identifier:
        case TokenKind::KwAuto:
        case TokenKind::KwLater:
        case TokenKind::KwSave:
        case TokenKind::KwInstance:
        case TokenKind::At:
        case TokenKind::ColonColon:
        case TokenKind::Star:
        case TokenKind::Amp:
        case TokenKind::Tilde:
        case TokenKind::Comma:
            break;
        case TokenKind::DotDot:
            if (index + 1 < tokens_.size() && tokens_[index + 1].kind == TokenKind::IntLiteral) {
                ++index;
            }
            break;
        default:
            return std::nullopt;
        }
    }
    return std::nullopt;
}

TypePtr Parser::parseTypeSuffix(TypePtr base) {
    for (;;) {
        if (match(TokenKind::Star)) {
            auto pointer = std::make_unique<TypeNode>();
            pointer->kind = AstTypeKind::Pointer;
            pointer->span = base ? base->span : spanOf(current());
            pointer->element = std::move(base);
            nesting_->wrap();
            base = std::move(pointer);
            continue;
        }

        if (match(TokenKind::Amp)) {
            auto reference = std::make_unique<TypeNode>();
            reference->kind = AstTypeKind::Reference;
            reference->span = base ? base->span : spanOf(current());
            reference->element = std::move(base);
            nesting_->wrap();
            base = std::move(reference);
            continue;
        }

        if (match(TokenKind::LBracket)) {
            auto array = std::make_unique<TypeNode>();
            array->kind = AstTypeKind::Array;
            array->span = base ? base->span : spanOf(current());
            array->element = std::move(base);

            if (match(TokenKind::Star)) {
                array->size = nullptr;
            } else if (!at(TokenKind::RBracket)) {
                array->size = parseExpression();
            }
            expect(TokenKind::RBracket, "']'");
            nesting_->wrap();
            base = std::move(array);
            continue;
        }

        if (match(TokenKind::Tilde)) {
            auto pointer = std::make_unique<TypeNode>();
            pointer->kind = AstTypeKind::Pointer;
            pointer->span = base ? base->span : spanOf(current());
            pointer->strong = true;
            pointer->element = std::move(base);
            nesting_->wrap();
            base = std::move(pointer);
            continue;
        }

        if (match(TokenKind::DotDot)) {
            if (base && at(TokenKind::IntLiteral)) {
                const auto limit = integerBits(textOf(current()));
                if (limit && *limit <= std::numeric_limits<int>::max()) {
                    base->variadicLimit = static_cast<int>(*limit);
                } else {
                    error(current(), 3, 2, "parameter limit is too large");
                }
                ++pos_;
            }
            continue;
        }

        break;
    }

    return base;
}

Param Parser::parseParam() {
    Param param;
    param.span = spanOf(current());
    param.save = match(TokenKind::KwSave);

    if (match(TokenKind::KwThis)) {
        param.isThis = true;
        param.name = "this";
    } else if (at(TokenKind::Identifier) && (peek(1).kind == TokenKind::Colon || peek(1).kind == TokenKind::Arrow)) {
        param.name = textOf(current());
        ++pos_;
        if (!match(TokenKind::Colon)) {
            match(TokenKind::Arrow);
        }
        if (!param.save) {
            param.save = match(TokenKind::KwSave);
        }
        param.type = parseType();
    } else if (at(TokenKind::Identifier) && peek(1).kind == TokenKind::LBracket) {
        // name[count]: type
        std::size_t scan = pos_ + 2;
        int depth = 1;
        while (scan < tokens_.size() && depth > 0) {
            if (tokens_[scan].kind == TokenKind::LBracket) {
                ++depth;
            } else if (tokens_[scan].kind == TokenKind::RBracket) {
                --depth;
            }
            ++scan;
        }
        const bool followedByType =
            scan < tokens_.size() && (tokens_[scan].kind == TokenKind::Colon || tokens_[scan].kind == TokenKind::Arrow);

        if (followedByType) {
            param.name = textOf(current());
            ++pos_;
            expect(TokenKind::LBracket, "'['");
            param.count = parseExpression();
            expect(TokenKind::RBracket, "']'");
            if (!match(TokenKind::Colon)) {
                match(TokenKind::Arrow);
            }
            if (!param.save) {
                param.save = match(TokenKind::KwSave);
            }
            param.type = parseType();
        }
    }

    if (param.name.empty()) {
        if (!param.save) {
            param.save = match(TokenKind::KwSave);
        }
        param.type = parseType();
        if (at(TokenKind::Identifier)) {
            param.name = textOf(current());
            ++pos_;
        }
    }

    if (match(TokenKind::Assign)) {
        param.defaultValue = parseExpression();
    }

    return param;
}

std::vector<Param> Parser::parseParams() {
    std::vector<Param> params;
    expect(TokenKind::LParen, "'('");
    if (match(TokenKind::RParen)) {
        return params;
    }

    while (!atEnd()) {
        params.push_back(parseParam());
        if (!match(TokenKind::Comma)) {
            break;
        }
    }
    expect(TokenKind::RParen, "')'");
    return params;
}

std::optional<ReturnClause> Parser::parseReturnClause() {
    if (!at(TokenKind::Colon) && !at(TokenKind::Arrow)) {
        return std::nullopt;
    }

    ReturnClause clause;
    clause.span = spanOf(current());
    ++pos_;

    // Named returns use `-> {a: T | b: U}: uobj`.
    if (at(TokenKind::LBrace)) {
        ++pos_;
        auto unionType = std::make_unique<TypeNode>();
        unionType->kind = AstTypeKind::Union;
        unionType->span = clause.span;
        while (!atEnd() && !at(TokenKind::RBrace)) {
            NamedReturn nr;
            if (at(TokenKind::Identifier)) {
                nr.name = textOf(current());
                ++pos_;
            }
            if (match(TokenKind::Colon)) {
                nr.type = parseType();
            } else {
                nr.type = nullptr;
            }
            unionType->fields.emplace_back(nr.name, nullptr); // clause.named owns the types.
            clause.named.push_back(std::move(nr));
            if (match(TokenKind::Pipe)) {
                continue;
            }
            match(TokenKind::Comma);
        }
        expect(TokenKind::RBrace, "'}'");
        // Back-compat: expose union as types[0], trailing tag (uobj) as types[1].
        clause.types.push_back(std::move(unionType));
        if (match(TokenKind::Colon)) {
            clause.types.push_back(parseType());
            while (match(TokenKind::Colon)) {
                clause.types.push_back(parseType());
            }
        }
        return clause;
    }

    if (at(TokenKind::Identifier) && peek(1).kind == TokenKind::Colon) {
        clause.name = textOf(current());
        ++pos_;
        ++pos_;
    }

    clause.types.push_back(parseType());
    while (match(TokenKind::Colon)) {
        clause.types.push_back(parseType());
    }
    return clause;
}

std::vector<StmtPtr> Parser::parseBlock() {
    std::vector<StmtPtr> statements;
    expect(TokenKind::LBrace, "'{'");
    while (!atEnd() && !at(TokenKind::RBrace)) {
        const auto before = pos_;
        StmtPtr stmt = parseStatement();
        if (pos_ == before) {
            error(current(), 2, 5, "parser made no progress; skipping token");
            ++pos_;
        }
        if (stmt) {
            statements.push_back(std::move(stmt));
        }
    }
    expect(TokenKind::RBrace, "'}'");
    return statements;
}

StmtPtr Parser::parseStatement() {
    Nesting nesting(*this);
    if (atEnd()) {
        return nullptr;
    }

    if (at(TokenKind::Dollar)) {
        const Token begin = current();
        std::vector<Decorator> decorators = parseDecorators();
        if (isDeclStart(current().kind)) {
            DeclPtr decl = parseDecl();
            if (decl) {
                for (auto& decorator : decorators) {
                    decl->decorators.push_back(std::move(decorator));
                }
            }
            auto stmt = std::make_unique<Stmt>();
            stmt->span = spanOf(begin);
            if (decl && (decl->kind == DeclKind::Var || decl->kind == DeclKind::VarBlock)) {
                stmt->kind = StmtKind::Var;
                stmt->decl = std::move(decl);
            }
            return stmt;
        }
        ExprPtr expr = parseExpression();
        if (expr) {
            for (auto& decorator : decorators) {
                expr->decorators.push_back(std::move(decorator));
            }
        }
        auto stmt = std::make_unique<Stmt>();
        stmt->kind = StmtKind::Expr;
        stmt->span = spanOf(begin);
        stmt->expr = std::move(expr);
        return stmt;
    }

    if (match(TokenKind::Semicolon)) {
        auto stmt = std::make_unique<Stmt>();
        stmt->kind = StmtKind::Empty;
        stmt->span = spanOf(tokens_[pos_ - 1]);
        return stmt;
    }
    if (at(TokenKind::KwVar)) {
        ++pos_;
        return parseVarStatement();
    }
    if (at(TokenKind::KwReturn)) {
        return parseReturn();
    }
    if (at(TokenKind::KwIf)) {
        return parseIf();
    }
    if (at(TokenKind::KwMatch)) {
        return parseMatch();
    }
    if (at(TokenKind::KwWhile)) {
        return parseWhile();
    }
    if (at(TokenKind::KwFor)) {
        return parseFor();
    }
    if (match(TokenKind::KwBreak)) {
        auto stmt = std::make_unique<Stmt>();
        stmt->kind = StmtKind::Break;
        stmt->span = spanOf(tokens_[pos_ - 1]);
        match(TokenKind::Semicolon);
        return stmt;
    }
    if (match(TokenKind::KwContinue)) {
        auto stmt = std::make_unique<Stmt>();
        stmt->kind = StmtKind::Continue;
        stmt->span = spanOf(tokens_[pos_ - 1]);
        match(TokenKind::Semicolon);
        return stmt;
    }
    if (at(TokenKind::LBrace)) {
        auto stmt = std::make_unique<Stmt>();
        stmt->kind = StmtKind::Block;
        stmt->span = spanOf(current());
        stmt->body = parseBlock();
        return stmt;
    }

    if (at(TokenKind::KwStable) || at(TokenKind::KwUnstable) || at(TokenKind::KwInline) || at(TokenKind::KwConst) ||
        at(TokenKind::KwLocal)) {
        const Token start = current();
        DeclPtr decl = parseDecl();
        if (decl && (decl->kind == DeclKind::Var || decl->kind == DeclKind::VarBlock)) {
            auto stmt = std::make_unique<Stmt>();
            stmt->kind = StmtKind::Var;
            stmt->span = decl->span;
            stmt->decl = std::move(decl);
            return stmt;
        }
        auto stmt = std::make_unique<Stmt>();
        stmt->kind = StmtKind::Empty;
        stmt->span = spanOf(start);
        return stmt;
    }

    // Legacy declaration form: `int i = 0;` / `char key = ...;`.
    if (at(TokenKind::Identifier) && peek(1).kind == TokenKind::Identifier) {
        auto stmt = std::make_unique<Stmt>();
        stmt->kind = StmtKind::Var;
        stmt->span = spanOf(current());

        auto decl = std::make_unique<Decl>();
        decl->kind = DeclKind::Var;
        decl->span = spanOf(current());

        VarItem item;
        item.span = spanOf(current());
        item.type = parseType();
        const Token& name = expect(TokenKind::Identifier, "variable name");
        item.names.push_back(textOf(name));
        if (match(TokenKind::Assign)) {
            item.init = parseExpression();
        }
        decl->vars.push_back(std::move(item));
        stmt->decl = std::move(decl);
        match(TokenKind::Semicolon);
        return stmt;
    }

    auto stmt = std::make_unique<Stmt>();
    stmt->kind = StmtKind::Expr;
    stmt->span = spanOf(current());
    ExprPtr expr = parseExpression();

    // An expression can supply the type, as in `now(buf)?->char[n] buffer = [...];`.
    if (at(TokenKind::Identifier) && peek(1).kind == TokenKind::Assign) {
        auto decl = std::make_unique<Decl>();
        decl->kind = DeclKind::Var;
        decl->span = spanOf(current());
        decl->typeExpression = std::move(expr);

        VarItem item;
        item.span = spanOf(current());
        item.names.push_back(textOf(current()));
        ++pos_;
        ++pos_;
        item.init = parseExpression();
        decl->vars.push_back(std::move(item));

        stmt->kind = StmtKind::Var;
        stmt->decl = std::move(decl);
        match(TokenKind::Semicolon);
        return stmt;
    }

    stmt->expr = std::move(expr);
    if (!match(TokenKind::Semicolon) && !at(TokenKind::RBrace) && !atEnd()) {
        error(current(), 2, 4, "expected ';' after expression");
    }
    return stmt;
}

StmtPtr Parser::parseVarStatement() {
    auto stmt = std::make_unique<Stmt>();
    stmt->kind = StmtKind::Var;
    stmt->span = spanOf(current());
    stmt->decl = parseVarDecl();
    return stmt;
}

StmtPtr Parser::parseIf() {
    auto stmt = std::make_unique<Stmt>();
    stmt->kind = StmtKind::If;
    stmt->span = spanOf(current());
    ++pos_;

    expect(TokenKind::LParen, "'('");
    stmt->cond = parseExpression();
    expect(TokenKind::RParen, "')'");
    stmt->body = parseBlock();

    if (match(TokenKind::KwElse)) {
        if (at(TokenKind::KwIf)) {
            stmt->elseBody.push_back(parseStatement());
        } else if (at(TokenKind::LBrace)) {
            stmt->elseBody = parseBlock();
        } else {
            error(current(), 2, 5, "expected 'if' or '{' after else");
        }
    }

    match(TokenKind::Semicolon);
    return stmt;
}

StmtPtr Parser::parseWhile() {
    auto stmt = std::make_unique<Stmt>();
    stmt->kind = StmtKind::While;
    stmt->span = spanOf(current());
    ++pos_;

    expect(TokenKind::LParen, "'('");
    stmt->cond = parseExpression();
    expect(TokenKind::RParen, "')'");
    stmt->body = parseBlock();
    match(TokenKind::Semicolon);
    return stmt;
}

StmtPtr Parser::parseMatch() {
    const Token begin = current();
    ++pos_;
    auto stmt = std::make_unique<Stmt>();
    stmt->kind = StmtKind::Match;
    stmt->expr = parseExpression();
    expect(TokenKind::KwAs, "'as'");
    stmt->matchVar = textOf(expect(TokenKind::Identifier, "match binding"));
    expect(TokenKind::LBrace, "'{'");

    bool sawWildcard = false;
    while (at(TokenKind::LParen)) {
        const Token armStart = tokens_[pos_++];
        MatchArm arm;
        arm.span = spanOf(armStart);
        if (sawWildcard) {
            error(armStart, 5, 1, "the wildcard match arm must be last");
        }
        if (at(TokenKind::Identifier) && textOf(current()) == "_" && peek(1).kind == TokenKind::RParen) {
            ++pos_;
            sawWildcard = true;
        } else {
            arm.cond = parseExpression();
        }
        expect(TokenKind::RParen, "')'");
        if (at(TokenKind::LBrace)) {
            arm.body = parseBlock();
            match(TokenKind::Semicolon);
        } else if (at(TokenKind::RBrace) || atEnd()) {
            error(current(), 5, 2, "expected a statement in match arm");
        } else {
            arm.body.push_back(parseStatement());
        }
        stmt->matchArms.push_back(std::move(arm));
    }
    if (stmt->matchArms.empty()) {
        error(current(), 5, 3, "expected a parenthesized match arm");
    }
    const Token end = expect(TokenKind::RBrace, "'}'");
    stmt->span = spanFrom(begin, end);
    match(TokenKind::Semicolon);
    return stmt;
}

std::optional<std::size_t> Parser::findRangeStep() const {
    // The final top-level parenthesized suffix before 'as' is the step.
    // Group an end expression that itself ends in a call with arguments.
    int depth = 0;
    std::size_t open = pos_;
    for (std::size_t i = pos_; i < tokens_.size(); ++i) {
        switch (tokens_[i].kind) {
        case TokenKind::LParen:
        case TokenKind::LBracket:
        case TokenKind::LBrace:
            if (depth++ == 0) {
                open = i;
            }
            break;
        case TokenKind::RParen:
        case TokenKind::RBracket:
        case TokenKind::RBrace:
            if (depth == 0) {
                return std::nullopt;
            }
            if (--depth == 0 && open != pos_ && tokens_[open].kind == TokenKind::LParen && i + 1 < tokens_.size() &&
                tokens_[i + 1].kind == TokenKind::KwAs) {
                // Keep existing calls such as end() valid as an end bound.
                const auto preceding = tokens_[open - 1].kind;
                if (i != open + 1 ||
                    (preceding != TokenKind::Identifier && preceding != TokenKind::Gt && preceding != TokenKind::Shr)) {
                    return open;
                }
            }
            break;
        case TokenKind::KwAs:
        case TokenKind::Semicolon:
            if (depth == 0) {
                return std::nullopt;
            }
            break;
        default:
            break;
        }
    }
    return std::nullopt;
}

StmtPtr Parser::parseFor() {
    auto stmt = std::make_unique<Stmt>();
    stmt->kind = StmtKind::ForRange;
    stmt->span = spanOf(current());
    ++pos_;

    expect(TokenKind::LParen, "'('");

    bool cStyle = false;
    if (at(TokenKind::KwVar) || at(TokenKind::Semicolon) ||
        (at(TokenKind::Identifier) && isAssignmentOperator(peek(1).kind))) {
        cStyle = true;
    } else if (at(TokenKind::Identifier) && peek(1).kind == TokenKind::Identifier &&
               peek(2).kind == TokenKind::Assign) {
        cStyle = true;
    }

    if (cStyle) {
        stmt->kind = StmtKind::ForC;

        if (match(TokenKind::Semicolon)) {
            // Empty initializer.
        } else if (at(TokenKind::KwVar)) {
            ++pos_;
            stmt->init = parseVarStatement();
        } else if (at(TokenKind::Identifier) && peek(1).kind == TokenKind::Identifier) {
            // Legacy declaration form: for (int i = 0; ...; ...).
            auto init = std::make_unique<Stmt>();
            init->kind = StmtKind::Var;
            init->span = spanOf(current());
            auto decl = std::make_unique<Decl>();
            decl->kind = DeclKind::Var;
            decl->span = spanOf(current());

            VarItem item;
            item.span = spanOf(current());
            item.type = parseType();
            const Token& name = expect(TokenKind::Identifier, "variable name");
            item.names.push_back(textOf(name));
            if (match(TokenKind::Assign)) {
                item.init = parseExpression();
            }
            decl->vars.push_back(std::move(item));
            init->decl = std::move(decl);
            expect(TokenKind::Semicolon, "';'");
            stmt->init = std::move(init);
        } else {
            auto init = std::make_unique<Stmt>();
            init->kind = StmtKind::Expr;
            init->span = spanOf(current());
            init->expr = parseExpression();
            expect(TokenKind::Semicolon, "';'");
            stmt->init = std::move(init);
        }

        if (!at(TokenKind::Semicolon)) {
            stmt->cond = parseExpression();
        }
        expect(TokenKind::Semicolon, "';'");
        if (!at(TokenKind::RParen)) {
            stmt->step = parseExpression();
        }
        expect(TokenKind::RParen, "')'");
        stmt->body = parseBlock();
        match(TokenKind::Semicolon);
        return stmt;
    }

    if (isRangeComparison(current().kind)) {
        stmt->rangeStartOp = textOf(tokens_[pos_++]);
    }
    stmt->rangeStart = parseExpression();
    expect(TokenKind::Ellipsis, "'...'");

    if (isRangeComparison(current().kind)) {
        stmt->rangeOp = textOf(tokens_[pos_++]);
    }

    const auto stepStart = findRangeStep();
    const auto outerStepStart = std::exchange(rangeStepStart_, stepStart);
    stmt->rangeEnd = parseExpression();
    rangeStepStart_ = outerStepStart;
    if (stepStart == pos_) {
        if (isRangeComparison(peek(1).kind) || peek(1).kind == TokenKind::RParen) {
            error(peek(1), 4, 1, "Unknown step parameter.");
            ++pos_;
            while (!atEnd() && !at(TokenKind::KwAs)) {
                ++pos_;
            }
        } else {
            ++pos_;
            stmt->step = parseExpression();
            expect(TokenKind::RParen, "')'");
        }
    }
    expect(TokenKind::KwAs, "'as'");
    const Token& variable = expect(TokenKind::Identifier, "loop variable");
    stmt->rangeVar = textOf(variable);

    expect(TokenKind::RParen, "')'");
    stmt->body = parseBlock();
    match(TokenKind::Semicolon);
    return stmt;
}

StmtPtr Parser::parseReturn() {
    auto stmt = std::make_unique<Stmt>();
    stmt->kind = StmtKind::Return;
    stmt->span = spanOf(current());
    ++pos_;

    if (!at(TokenKind::Semicolon) && !at(TokenKind::RBrace) && !atEnd()) {
        stmt->expr = parseExpression();
    }
    match(TokenKind::Semicolon);
    return stmt;
}

int Parser::precedenceOf(TokenKind kind) const {
    if (isAssignmentOperator(kind)) {
        return 1;
    }
    switch (kind) {
    case TokenKind::OrOr:
        return 3;
    case TokenKind::AndAnd:
        return 4;
    case TokenKind::Pipe:
        return 5;
    case TokenKind::Caret:
        return 6;
    case TokenKind::Amp:
        return 7;
    case TokenKind::Eq:
    case TokenKind::Neq:
        return 8;
    case TokenKind::Lt:
    case TokenKind::Gt:
    case TokenKind::Le:
    case TokenKind::Ge:
        return 9;
    case TokenKind::Shl:
    case TokenKind::Shr:
        return 10;
    case TokenKind::Plus:
    case TokenKind::Minus:
        return 11;
    case TokenKind::Star:
    case TokenKind::Slash:
    case TokenKind::Percent:
        return 12;
    default:
        return 0;
    }
}

bool Parser::isRightAssociative(TokenKind kind) const {
    return isAssignmentOperator(kind);
}

std::string Parser::binaryOperator(TokenKind kind) const {
    switch (kind) {
    case TokenKind::Assign:
        return "=";
    case TokenKind::PlusAssign:
        return "+=";
    case TokenKind::MinusAssign:
        return "-=";
    case TokenKind::StarAssign:
        return "*=";
    case TokenKind::SlashAssign:
        return "/=";
    case TokenKind::PercentAssign:
        return "%=";
    case TokenKind::AmpAssign:
        return "&=";
    case TokenKind::PipeAssign:
        return "|=";
    case TokenKind::CaretAssign:
        return "^=";
    case TokenKind::ShlAssign:
        return "<<=";
    case TokenKind::ShrAssign:
        return ">>=";
    case TokenKind::OrOr:
        return "||";
    case TokenKind::AndAnd:
        return "&&";
    case TokenKind::Pipe:
        return "|";
    case TokenKind::Caret:
        return "^";
    case TokenKind::Amp:
        return "&";
    case TokenKind::Eq:
        return "==";
    case TokenKind::Neq:
        return "!=";
    case TokenKind::Lt:
        return "<";
    case TokenKind::Gt:
        return ">";
    case TokenKind::Le:
        return "<=";
    case TokenKind::Ge:
        return ">=";
    case TokenKind::Shl:
        return "<<";
    case TokenKind::Shr:
        return ">>";
    case TokenKind::Plus:
        return "+";
    case TokenKind::Minus:
        return "-";
    case TokenKind::Star:
        return "*";
    case TokenKind::Slash:
        return "/";
    case TokenKind::Percent:
        return "%";
    default:
        return "?";
    }
}

std::vector<Decorator> Parser::parseDecorators() {
    std::vector<Decorator> decorators;
    while (at(TokenKind::Dollar)) {
        const Token dollar = current();
        ++pos_;
        Decorator decorator;
        decorator.span = spanOf(dollar);
        decorator.name = textOf(expect(TokenKind::Identifier, "decorator name"));
        if (match(TokenKind::Dot)) {
            decorator.field = textOf(expect(TokenKind::Identifier, "decorator field"));
            expect(TokenKind::Assign, "'='");
            decorator.args.push_back(parseExpression());
        } else if (match(TokenKind::LParen)) {
            if (!at(TokenKind::RParen)) {
                do {
                    decorator.args.push_back(parseExpression());
                } while (match(TokenKind::Comma));
            }
            expect(TokenKind::RParen, "')'");
        }
        decorators.push_back(std::move(decorator));
    }
    return decorators;
}

void Parser::parseContracts(FunctionVariant& variant) {
    if (!match(TokenKind::Hash)) {
        return;
    }
    if (match(TokenKind::Question)) {
        expect(TokenKind::LParen, "'('");
        variant.contractCond = parseExpression();
        expect(TokenKind::RParen, "')'");
        if (match(TokenKind::Hash) && at(TokenKind::LBrace)) {
            variant.defaultBody = parseBlock();
        }
    } else if (at(TokenKind::LBrace)) {
        variant.defaultBody = parseBlock();
    }
}

ExprPtr Parser::parseExpression(int minPrecedence) {
    Nesting nesting(*this);
    if (at(TokenKind::Dollar)) {
        std::vector<Decorator> decorators = parseDecorators();
        ExprPtr decorated = parseExpression(minPrecedence);
        if (decorated != nullptr) {
            for (auto& decorator : decorators) {
                decorated->decorators.push_back(std::move(decorator));
            }
        }
        return decorated;
    }

    ExprPtr left = parseUnary();
    if (!left) {
        return nullptr;
    }

    for (;;) {
        if (at(TokenKind::Question) && peek(1).kind != TokenKind::Arrow && minPrecedence <= 2) {
            nesting.wrap();
            const Token question = current();
            ++pos_;
            ExprPtr thenExpr = parseExpression();
            expect(TokenKind::Colon, "':'");
            ExprPtr elseExpr = parseExpression();

            auto expr = std::make_unique<Expr>();
            expr->kind = ExprKind::Conditional;
            expr->span = spanFrom(question, tokens_[pos_ - 1]);
            expr->lhs = std::move(left);
            expr->rhs = std::move(thenExpr);
            expr->third = std::move(elseExpr);
            left = std::move(expr);
            continue;
        }

        const TokenKind kind = current().kind;
        const int precedence = precedenceOf(kind);
        if (precedence == 0 || precedence < minPrecedence) {
            break;
        }

        nesting.wrap();
        const Token op = current();
        ++pos_;
        const int nextMin = isRightAssociative(kind) ? precedence : precedence + 1;
        ExprPtr right = parseExpression(nextMin);

        auto expr = std::make_unique<Expr>();
        if (isAssignmentOperator(kind)) {
            expr->kind = ExprKind::Assign;
        } else {
            expr->kind = ExprKind::Binary;
        }
        expr->span = spanFrom(op, tokens_[pos_ - 1]);
        expr->text = binaryOperator(kind);
        expr->lhs = std::move(left);
        expr->rhs = std::move(right);
        left = std::move(expr);
    }

    return left;
}

ExprPtr Parser::parseUnary() {
    const Token op = current();
    if (at(TokenKind::Plus) || at(TokenKind::Minus) || at(TokenKind::Bang) || at(TokenKind::Tilde) ||
        at(TokenKind::Star) || at(TokenKind::Amp) || at(TokenKind::PlusPlus) || at(TokenKind::MinusMinus)) {
        ++pos_;
        Nesting nesting(*this);
        ExprPtr operand = parseUnary();

        auto expr = std::make_unique<Expr>();
        expr->kind = ExprKind::Unary;
        expr->span = spanFrom(op, tokens_[pos_ - 1]);
        expr->text = textOf(op);
        expr->lhs = std::move(operand);
        return expr;
    }

    ExprPtr primary = parsePrimary();
    return parsePostfix(std::move(primary));
}

ExprPtr Parser::parsePostfix(ExprPtr base) {
    if (!base) {
        return nullptr;
    }

    for (;;) {
        // Type cast: expr -> Type  /  expr ?-> Type (safe cast)
        if (at(TokenKind::Arrow) || (at(TokenKind::Question) && peek(1).kind == TokenKind::Arrow)) {
            bool safe = false;
            if (at(TokenKind::Question)) {
                ++pos_;
                safe = true;
            }
            ++pos_;
            TypePtr type = parseType(true);
            auto cast = std::make_unique<Expr>();
            cast->kind = ExprKind::Binary;
            cast->text = safe ? "?->" : "->";
            cast->span = base ? base->span : spanOf(current());
            cast->lhs = std::move(base);
            auto typeExpr = std::make_unique<Expr>();
            typeExpr->kind = ExprKind::Name;
            typeExpr->span = type ? type->span : cast->span;
            std::string tn;
            if (type) {
                if (type->kind == AstTypeKind::Named && !type->name.empty()) {
                    for (size_t i = 0; i < type->name.size(); ++i) {
                        if (i) {
                            tn += "::";
                        }
                        tn += type->name[i];
                    }
                } else if (type->kind == AstTypeKind::Pointer && type->element &&
                           type->element->kind == AstTypeKind::Named && !type->element->name.empty()) {
                    for (size_t i = 0; i < type->element->name.size(); ++i) {
                        if (i) {
                            tn += "::";
                        }
                        tn += type->element->name[i];
                    }
                    tn += "*";
                } else if (type->kind == AstTypeKind::Bracket && type->element &&
                           type->element->kind == AstTypeKind::Named && !type->element->name.empty()) {
                    tn = "[";
                    for (size_t i = 0; i < type->element->name.size(); ++i) {
                        if (i) {
                            tn += "::";
                        }
                        tn += type->element->name[i];
                    }
                    tn += "]";
                } else {
                    tn = "auto";
                }
            }
            if (tn.empty()) {
                tn = "auto";
            }
            typeExpr->text = tn;
            typeExpr->path = {tn};
            typeExpr->targetType = std::move(type);
            cast->rhs = std::move(typeExpr);
            nesting_->wrap();
            base = std::move(cast);
            continue;
        }
        if (at(TokenKind::LParen) && rangeStepStart_ == pos_) {
            break;
        }
        if (at(TokenKind::LParen)) {
            nesting_->wrap();
            base = parseCallArguments(std::move(base));
            continue;
        }

        if (match(TokenKind::LBracket)) {
            auto expr = std::make_unique<Expr>();
            expr->kind = ExprKind::Index;
            expr->span = spanOf(tokens_[pos_ - 1]);
            expr->lhs = std::move(base);
            expr->rhs = parseExpression();
            expect(TokenKind::RBracket, "']'");
            nesting_->wrap();
            base = std::move(expr);
            continue;
        }

        if (at(TokenKind::Dot) || at(TokenKind::FatArrow)) {
            const Token op = current();
            ++pos_;
            const Token member = op.kind == TokenKind::Dot && at(TokenKind::KwThis)
                                     ? tokens_[pos_++]
                                     : expect(TokenKind::Identifier, "member name");

            auto name = std::make_unique<Expr>();
            name->kind = ExprKind::Name;
            name->span = spanOf(member);
            name->path.push_back(textOf(member));
            name->text = name->path.front();

            auto expr = std::make_unique<Expr>();
            expr->kind = ExprKind::Member;
            expr->span = spanFrom(op, member);
            expr->text = textOf(op);
            expr->lhs = std::move(base);
            expr->rhs = std::move(name);
            nesting_->wrap();
            base = std::move(expr);
            continue;
        }

        if (at(TokenKind::PlusPlus) || at(TokenKind::MinusMinus)) {
            const Token op = current();
            ++pos_;

            auto expr = std::make_unique<Expr>();
            expr->kind = ExprKind::Postfix;
            expr->span = spanFrom(op, op);
            expr->text = textOf(op);
            expr->flag = true;
            expr->lhs = std::move(base);
            nesting_->wrap();
            base = std::move(expr);
            continue;
        }

        break;
    }

    return base;
}

ExprPtr Parser::parseCallArguments(ExprPtr callee) {
    const Token open = expect(TokenKind::LParen, "'('");
    auto call = std::make_unique<Expr>();
    call->kind = ExprKind::Call;
    call->span = spanOf(open);
    call->lhs = std::move(callee);

    if (!at(TokenKind::RParen)) {
        while (!atEnd()) {
            if (at(TokenKind::Identifier) && peek(1).kind == TokenKind::Assign) {
                auto named = std::make_unique<Expr>();
                named->kind = ExprKind::NamedArg;
                named->span = spanOf(current());
                named->text = textOf(current());
                ++pos_;
                ++pos_;
                named->rhs = parseExpression();
                call->args.push_back(std::move(named));
            } else {
                call->args.push_back(parseExpression());
            }

            if (!match(TokenKind::Comma)) {
                break;
            }
        }
    }

    const Token close = expect(TokenKind::RParen, "')'");
    call->span = spanFrom(open, close);
    return call;
}

ExprPtr Parser::parsePrimary() {
    auto expr = std::make_unique<Expr>();
    expr->span = spanOf(current());

    switch (current().kind) {
    case TokenKind::IntLiteral:
        expr->kind = ExprKind::IntLiteral;
        expr->text = textOf(current());
        if (integerBits(expr->text).value_or(0) > std::numeric_limits<std::uint32_t>::max()) {
            expr->integerWidth = 64;
        }
        ++pos_;
        return expr;

    case TokenKind::FloatLiteral:
        expr->kind = ExprKind::FloatLiteral;
        expr->text = textOf(current());
        ++pos_;
        return expr;

    case TokenKind::StringLiteral:
        expr->kind = ExprKind::StringLiteral;
        expr->text = textOf(current());
        ++pos_;
        return expr;

    case TokenKind::CharLiteral:
        expr->kind = ExprKind::CharLiteral;
        expr->text = textOf(current());
        ++pos_;
        return expr;

    case TokenKind::KwTrue:
    case TokenKind::KwFalse:
        expr->kind = ExprKind::BoolLiteral;
        expr->text = textOf(current());
        ++pos_;
        return expr;

    case TokenKind::KwThis:
        expr->kind = ExprKind::Name;
        expr->path.push_back("this");
        expr->text = "this";
        ++pos_;
        return expr;

    case TokenKind::KwAuto:
    case TokenKind::KwLater:
    case TokenKind::KwInstance:
        expr->kind = ExprKind::Name;
        expr->path.push_back(textOf(current()));
        expr->text = expr->path.front();
        ++pos_;
        if (expr->text == "instance" && match(TokenKind::At)) {
            expr->kind = ExprKind::Instance;
            expr->text = "instance";
            Nesting nesting(*this);
            expr->rhs = parsePrimary();
        }
        return expr;

    case TokenKind::Identifier:
        expr->kind = ExprKind::Name;
        expr->path.push_back(textOf(current()));
        ++pos_;
        while (match(TokenKind::ColonColon)) {
            const Token& part = expect(TokenKind::Identifier, "name");
            expr->path.push_back(textOf(part));
        }
        expr->text = expr->path.back();
        if (const auto after = findAdjacentTypeArgumentEnd(); after && tokens_[*after].kind == TokenKind::LParen) {
            expr->typeArgs = parseTypeArguments();
        }
        return expr;

    case TokenKind::At:
        return parseCompilerCallExpression();

    case TokenKind::LParen: {
        const Token open = current();
        ++pos_;
        if (at(TokenKind::RParen) && peek(1).kind == TokenKind::LBrace) {
            ++pos_;
            expr->kind = ExprKind::Lambda;
            expr->stmts = parseBlock();
            expr->span = spanFrom(open, tokens_[pos_ - 1]);
            return expr;
        }
        if (at(TokenKind::KwThis) && peek(1).kind == TokenKind::RParen) {
            ++pos_;
            expr->span = spanFrom(open, tokens_[pos_++]);
            expr->kind = ExprKind::Argumentation;
            return expr;
        }
        ExprPtr inner = parseExpression();
        const Token close = expect(TokenKind::RParen, "')'");
        if (inner) {
            inner->span = spanFrom(open, close);
        }
        return inner;
    }

    case TokenKind::LBracket:
        return parseInitList();

    case TokenKind::LBrace:
        return parseBlockExpression();

    default:
        error(current(), 2, 6, "expected an expression, got '" + std::string(tokenKindName(current().kind)) + "'");
        expr->kind = ExprKind::Name;
        expr->text = "<error>";
        expr->path.push_back("<error>");
        ++pos_;
        return expr;
    }
}

ExprPtr Parser::parseInitList() {
    const Token open = expect(TokenKind::LBracket, "'['");
    auto expr = std::make_unique<Expr>();
    expr->kind = ExprKind::InitList;
    expr->span = spanOf(open);

    if (!at(TokenKind::RBracket)) {
        while (!atEnd()) {
            expr->args.push_back(parseExpression());
            if (!match(TokenKind::Comma)) {
                break;
            }
        }
    }

    const Token close = expect(TokenKind::RBracket, "']'");
    expr->span = spanFrom(open, close);
    return expr;
}

ExprPtr Parser::parseBlockExpression() {
    const Token open = expect(TokenKind::LBrace, "'{'");
    auto expr = std::make_unique<Expr>();
    expr->kind = ExprKind::BlockExpr;
    expr->span = spanOf(open);

    while (!atEnd() && !at(TokenKind::RBrace)) {
        const auto before = pos_;
        StmtPtr stmt = parseStatement();
        if (pos_ == before) {
            error(current(), 2, 5, "parser made no progress; skipping token");
            ++pos_;
        }
        if (stmt) {
            expr->stmts.push_back(std::move(stmt));
        }
    }

    const Token close = expect(TokenKind::RBrace, "'}'");
    expr->span = spanFrom(open, close);
    return expr;
}

ExprPtr Parser::parseCompilerCallExpression() {
    const Token atToken = expect(TokenKind::At, "'@'");
    auto expr = std::make_unique<Expr>();
    expr->kind = ExprKind::CompilerCall;
    expr->span = spanOf(atToken);
    expr->flag = match(TokenKind::Bang);

    const Token& name = expect(TokenKind::Identifier, "compiler function name");
    expr->text = textOf(name);

    if (match(TokenKind::LParen)) {
        if (!at(TokenKind::RParen)) {
            while (!atEnd()) {
                expr->args.push_back(parseExpression());
                if (!match(TokenKind::Comma)) {
                    break;
                }
            }
        }
        expect(TokenKind::RParen, "')'");
    }

    return expr;
}

} // namespace nlang
