// --==:: N Language. ::==--
// Module: N -> Compiler -> Core -> Parser

#pragma once

#include "nlang/ast/ast.h"
#include "nlang/common/diagnostics.h"
#include "nlang/common/source.h"
#include "nlang/lexer/token.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace nlang {

class Parser {
public:
    Parser(const SourceManager& sources, SourceId source, std::vector<Token> tokens, Diagnostics& diagnostics);

    Module parseModule();

    bool ok() const {
        return errorsAtStart_ == diagnostics_.errorCount();
    }

private:
    class Nesting;
    Nesting* nesting_ = nullptr;
    unsigned initialDepth_ = 0;
    const Token& current() const;
    const Token& peek(std::size_t ahead) const;
    bool at(TokenKind kind) const;
    bool atEnd() const;
    bool match(TokenKind kind);
    const Token& expect(TokenKind kind, const char* what);
    SourceSpan spanOf(const Token& token) const;
    SourceSpan spanFrom(const Token& begin, const Token& end) const;
    std::string textOf(const Token& token) const;

    void error(const Token& token, std::uint32_t section, std::uint32_t code, std::string message);
    void synchronize();

    DeclPtr parseDecl();
    bool atTemplateDeclaration() const;
    std::vector<std::string> parseTemplateParams();
    DeclPtr parseVarDecl();
    DeclPtr parseVarBlock(const Token& begin);
    DeclPtr parseFunction(bool isOper);
    DeclPtr parseClassOrObject(DeclKind kind);
    DeclPtr parseForm();
    DeclPtr parseNamespace();
    DeclPtr parseCompilerCall();
    DeclPtr parseExtern(const Token& at);

    std::vector<DeclPtr> parseDeclBody(TokenKind terminator);
    std::vector<DeclPtr> parseClassMembers(const std::string& visibility);

    TypePtr parseType(bool inCast = false);
    TypePtr parseTypePrimary(bool inCast);
    TypePtr parseTypeSuffix(TypePtr base);
    bool looksLikeType() const;
    bool matchTemplateClose();
    std::vector<TypePtr> parseTypeArguments();
    std::optional<std::size_t> findAdjacentTypeArgumentEnd() const;

    Param parseParam();
    std::vector<Param> parseParams();
    std::optional<ReturnClause> parseReturnClause();
    void parseOperSignature(Decl& decl);

    std::vector<StmtPtr> parseBlock();
    StmtPtr parseStatement();
    StmtPtr parseVarStatement();
    StmtPtr parseIf();
    StmtPtr parseMatch();
    StmtPtr parseWhile();
    StmtPtr parseFor();
    std::optional<std::size_t> findRangeStep() const;
    StmtPtr parseReturn();

    ExprPtr parseExpression(int minPrecedence = 1);
    ExprPtr parseUnary();
    std::vector<Decorator> parseDecorators();
    void parseContracts(FunctionVariant& variant);
    ExprPtr parsePostfix(ExprPtr base);
    ExprPtr parsePrimary();
    ExprPtr parseInitList();
    ExprPtr parseBlockExpression();
    ExprPtr parseCompilerCallExpression();
    ExprPtr parseCallArguments(ExprPtr callee);

    int precedenceOf(TokenKind kind) const;
    std::string binaryOperator(TokenKind kind) const;
    bool isRightAssociative(TokenKind kind) const;

    void skipBalanced(TokenKind open, TokenKind close);

    const SourceManager& sources_;
    SourceId source_;
    std::vector<Token> tokens_;
    Diagnostics& diagnostics_;
    std::size_t pos_ = 0;
    std::optional<std::size_t> rangeStepStart_;
    std::size_t errorsAtStart_ = 0;
};

} // namespace nlang
