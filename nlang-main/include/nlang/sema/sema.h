// --==:: N Language. ::==--
// Module: N -> Compiler -> Core -> Analyzer

#pragma once

#include "nlang/ast/ast.h"
#include "nlang/common/diagnostics.h"
#include "nlang/common/source.h"

#include <cstddef>
#include <memory>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace nlang {

enum class TypeKind {
    Unknown,
    Error,
    Void,
    Int,
    Float,
    Bool,
    Char,
    String,
    Pointer,
    Array,
    Named,
    Auto,
};

struct Type {
    TypeKind kind = TypeKind::Unknown;
    std::string name;
    const Decl* decl = nullptr;

    bool isNumeric() const {
        return kind == TypeKind::Int || kind == TypeKind::Float;
    }

    bool isUnknownLike() const {
        return kind == TypeKind::Unknown || kind == TypeKind::Auto || kind == TypeKind::Error;
    }
};

std::string typeName(const Type& type);
int intBitsForName(const std::string& name);
bool isAutoType(const TypeNode* type);
bool sameType(const Type& a, const Type& b);

struct Symbol {
    enum class Kind {
        Variable,
        Parameter,
        Function,
        Class,
        Namespace,
        Type,
        Builtin,
        ReturnField,
    };

    std::string name;
    Kind kind = Kind::Variable;
    Type type;
    const Decl* decl = nullptr;
    bool isConst = false;
    const TypeNode* typeNode = nullptr;
};

struct SemanticModel {
    std::unordered_map<const Expr*, Type> exprTypes;
    std::unordered_map<const Expr*, const Symbol*> references;

    std::unordered_map<const Decl*, Type> declTypes;

    // Overloads share a name. Each declaration owns its variants.
    std::unordered_map<std::string, std::vector<const Decl*>> functions;
    std::unordered_map<const VarItem*, std::vector<const Symbol*>> variables;
    std::unordered_map<const Stmt*, const Symbol*> matchBindings;
    std::unordered_map<const TypeNode*, int> arrayLengths;
};

class Analyzer {
public:
    Analyzer(const Module& module, const SourceManager& sources, SourceId source, Diagnostics& diagnostics);

    // Only errors raised by this analysis count toward failure.
    bool analyze();

    const SemanticModel& model() const {
        return model_;
    }

private:
    struct Scope {
        Scope* parent = nullptr;
        std::unordered_map<std::string, std::unique_ptr<Symbol>> symbols;
    };

    Scope* pushScope(Scope* parent);
    Symbol* declare(Scope* scope, std::unique_ptr<Symbol> symbol, const SourceSpan& span);
    Symbol* lookup(Scope* scope, const std::string& name) const;
    Symbol* lookupAny(const std::string& name, Scope* start) const;

    void declareBuiltins();

    void registerDecl(Scope* scope, const Decl& decl);
    void checkDecl(Scope* scope, const Decl& decl);
    void checkFunction(Scope* scope, const Decl& decl);
    void checkRecordLayouts();
    void checkClass(Scope* scope, const Decl& decl);
    void checkVarDecl(Scope* scope, const Decl& decl);

    void checkBlock(Scope* scope, const std::vector<StmtPtr>& body);
    void checkStmt(Scope* scope, const Stmt& stmt);
    void checkVarStatement(Scope* scope, const Stmt& stmt);
    void bindArrayLengths(Scope* scope, const TypeNode* type);

    Type checkExpr(Scope* scope, const Expr& expr, bool asCallee = false, bool discardValue = false);
    void checkMutation(const Expr& target);
    Type convertType(Scope* scope, const TypeNode* type) const;

    bool isNumeric(const Type& type) const;
    Type commonNumeric(const Type& a, const Type& b) const;

    const Module& module_;
    const SourceManager& sources_;
    SourceId source_;
    Diagnostics& diagnostics_;
    SemanticModel model_;

    std::vector<std::unique_ptr<Scope>> scopes_;
    Scope* global_ = nullptr;

    Type currentReturnType_;
    bool hasNamedResult_ = false;
    std::vector<std::pair<const Stmt*, Type>>* lambdaReturns_ = nullptr;
    int loopDepth_ = 0;
    std::size_t errorsAtStart_ = 0;
};

} // namespace nlang
