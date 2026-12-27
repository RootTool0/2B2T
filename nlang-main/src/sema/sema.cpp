// --==:: N Language. ::==--
// Module: N -> Compiler -> Core -> Analyzer

#include "nlang/sema/sema.h"
#include "nlang/common/literal.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <cstdlib>
#include <string>
#include <utility>

namespace nlang {
namespace {

bool hasAttribute(const Decl& decl, const char* attribute) {
    return std::find(decl.attributes.begin(), decl.attributes.end(), std::string(attribute)) != decl.attributes.end();
}

bool isBuiltinTypeName(const std::string& name, Type& out) {
    if (name == "void" || name == "sout") {
        out.kind = TypeKind::Void;
        out.name = name;
        return true;
    }
    if (name == "int" || name == "ecode" || name == "usize" || name == "isize" || name == "size_t" ||
        name == "ssize_t" || name == "i8" || name == "i16" || name == "i32" || name == "i64" || name == "u8" ||
        name == "u16" || name == "u32" || name == "u64" || name == "nint") {
        out.kind = TypeKind::Int;
        out.name = name;
        return true;
    }
    if (name == "float" || name == "double" || name == "f32" || name == "f64" || name == "number") {
        out.kind = TypeKind::Float;
        out.name = name;
        return true;
    }
    if (name == "bool") {
        out.kind = TypeKind::Bool;
        out.name = name;
        return true;
    }
    if (name == "char") {
        out.kind = TypeKind::Char;
        out.name = name;
        return true;
    }
    if (name == "string" || name == "str" || name == "cstr") {
        out.kind = TypeKind::String;
        out.name = name;
        return true;
    }
    if (name == "auto" || name == "later") {
        out.kind = TypeKind::Auto;
        out.name = name;
        return true;
    }
    if (name == "uobj" || name == "aobj" || name == "dot" || name == "form") {
        out.kind = TypeKind::Named;
        out.name = name;
        return true;
    }
    return false;
}

std::optional<double> rangeStepLiteral(const Expr& expr) {
    if (expr.kind == ExprKind::Unary && expr.lhs && (expr.text == "+" || expr.text == "-")) {
        const auto operand = rangeStepLiteral(*expr.lhs);
        if (operand) {
            return expr.text == "-" ? -*operand : *operand;
        }
        return std::nullopt;
    }
    if (expr.kind != ExprKind::IntLiteral && expr.kind != ExprKind::FloatLiteral) {
        return std::nullopt;
    }
    return expr.kind == ExprKind::IntLiteral ? static_cast<double>(integerBits(expr.text).value_or(0))
                                             : parseFloatLiteral(expr.text);
}

} // namespace

std::string typeName(const Type& type) {
    switch (type.kind) {
    case TypeKind::Unknown:
        return "?";
    case TypeKind::Error:
        return "<error>";
    case TypeKind::Void:
        return "void";
    case TypeKind::Int:
        return type.name.empty() ? "int" : type.name;
    case TypeKind::Float:
        return type.name.empty() ? "float" : type.name;
    case TypeKind::Bool:
        return "bool";
    case TypeKind::Char:
        return "char";
    case TypeKind::String:
        return "string";
    case TypeKind::Pointer:
        return "pointer";
    case TypeKind::Array:
        return "array";
    case TypeKind::Named:
        return type.name;
    case TypeKind::Auto:
        return "auto";
    }
    return "?";
}

int intBitsForName(const std::string& name) {
    if (name == "i64" || name == "u64" || name == "nint" || name == "long" || name == "ulong" || name == "size_t" ||
        name == "ssize_t" || name == "usize" || name == "isize") {
        return 64;
    }
    if (name == "i16" || name == "u16" || name == "short" || name == "ushort") {
        return 16;
    }
    if (name == "i8" || name == "u8" || name == "byte" || name == "sbyte") {
        return 8;
    }
    return 32;
}

static std::string canonicalIntName(const std::string& name) {
    if (name == "int" || name == "i32") {
        return "i32";
    }
    if (name == "uint" || name == "u32" || name == "unsigned int") {
        return "u32";
    }
    return name;
}

static bool acceptsNull(const Type& target, const Type& value) {
    return value.kind == TypeKind::Pointer && value.name == "null" &&
           (target.kind == TypeKind::String || target.kind == TypeKind::Pointer);
}

bool sameType(const Type& a, const Type& b) {
    if (a.kind != b.kind) {
        return false;
    }
    // Scalar kinds alone lose the width distinction between i32 and i64.
    if (a.kind == TypeKind::Named || a.kind == TypeKind::Int || a.kind == TypeKind::Float || a.kind == TypeKind::Char ||
        a.kind == TypeKind::Bool || a.kind == TypeKind::Void || a.kind == TypeKind::String) {
        if (a.name.empty() && b.name.empty()) {
            return true;
        }
        if (a.kind == TypeKind::Int) {
            return canonicalIntName(a.name) == canonicalIntName(b.name);
        }
        if (a.kind == TypeKind::Float) {
            return (a.name == "f32") == (b.name == "f32");
        }
        return a.name == b.name;
    }
    return true;
}

Analyzer::Analyzer(const Module& module, const SourceManager& sources, SourceId source, Diagnostics& diagnostics)
    : module_(module), sources_(sources), source_(source), diagnostics_(diagnostics),
      errorsAtStart_(diagnostics.errorCount()) {}

Analyzer::Scope* Analyzer::pushScope(Scope* parent) {
    auto scope = std::make_unique<Scope>();
    scope->parent = parent;
    Scope* raw = scope.get();
    scopes_.push_back(std::move(scope));
    return raw;
}

Symbol* Analyzer::declare(Scope* scope, std::unique_ptr<Symbol> symbol, const SourceSpan& span) {
    const std::string name = symbol->name;
    auto it = scope->symbols.find(name);
    if (it != scope->symbols.end()) {
        diagnostics_.error(Stage::Sema, 1, 1, "redefinition of '" + name + "'", span);
        return it->second.get();
    }

    Symbol* raw = symbol.get();
    scope->symbols.emplace(name, std::move(symbol));
    return raw;
}

Symbol* Analyzer::lookup(Scope* scope, const std::string& name) const {
    for (Scope* current = scope; current != nullptr; current = current->parent) {
        auto it = current->symbols.find(name);
        if (it != current->symbols.end()) {
            return it->second.get();
        }
    }
    // Namespaces are flattened to `ns::name`, but code inside the namespace
    // still refers to members by their short name.
    const std::string suffix = "::" + name;
    for (Scope* current = scope; current != nullptr; current = current->parent) {
        Symbol* found = nullptr;
        for (const auto& entry : current->symbols) {
            if (entry.first.starts_with("$module")) {
                continue;
            }
            if (entry.first.size() <= suffix.size() ||
                entry.first.compare(entry.first.size() - suffix.size(), suffix.size(), suffix) != 0) {
                continue;
            }
            if (found != nullptr) {
                return nullptr; // ambiguous
            }
            found = entry.second.get();
        }
        if (found != nullptr) {
            return found;
        }
    }
    return nullptr;
}

Symbol* Analyzer::lookupAny(const std::string& name, Scope* start) const {
    return lookup(start, name);
}

void Analyzer::declareBuiltins() {
    global_ = pushScope(nullptr);

    const char* types[] = {"void",   "sout",  "int",    "ecode", "usize", "isize",  "size_t", "ssize_t",
                           "i8",     "i16",   "i32",    "i64",   "u8",    "u16",    "u32",    "u64",
                           "nint",   "float", "double", "f32",   "f64",   "number", "bool",   "char",
                           "string", "str",   "cstr",   "auto",  "later", "uobj",   "aobj",   "dot"};
    for (const char* name : types) {
        auto symbol = std::make_unique<Symbol>();
        symbol->name = name;
        symbol->kind = Symbol::Kind::Type;
        isBuiltinTypeName(name, symbol->type);
        global_->symbols.emplace(name, std::move(symbol));
    }
}

bool isAutoType(const TypeNode* type) {
    return type && type->kind == AstTypeKind::Named && type->name.size() == 1 && type->name.front() == "auto";
}

bool Analyzer::analyze() {
    declareBuiltins();

    for (const auto& decl : module_.decls) {
        registerDecl(global_, *decl);
    }
    for (const auto& decl : module_.decls) {
        checkDecl(global_, *decl);
    }
    checkRecordLayouts();

    return diagnostics_.errorCount() == errorsAtStart_;
}

void Analyzer::registerDecl(Scope* scope, const Decl& decl) {
    switch (decl.kind) {
    case DeclKind::Function:
    case DeclKind::Oper: {
        if (decl.name.empty()) {
            break;
        }
        auto it = scope->symbols.find(decl.name);
        if (it != scope->symbols.end() && it->second->kind != Symbol::Kind::Function) {
            diagnostics_.error(Stage::Sema, 1, 1, "redefinition of '" + decl.name + "'", decl.span);
            break;
        }
        if (it == scope->symbols.end()) {
            auto symbol = std::make_unique<Symbol>();
            symbol->name = decl.name;
            symbol->kind = Symbol::Kind::Function;
            symbol->decl = &decl;
            if (!decl.variants.empty() && decl.variants[0].ret && !decl.variants[0].ret->types.empty()) {
                symbol->type = convertType(scope, decl.variants[0].ret->types[0].get());
            } else {
                symbol->type = Type{TypeKind::Void, "void", nullptr};
            }
            scope->symbols.emplace(decl.name, std::move(symbol));
        }
        model_.functions[decl.name].push_back(&decl);
        break;
    }

    case DeclKind::Class:
    case DeclKind::Object:
    case DeclKind::Form: {
        auto symbol = std::make_unique<Symbol>();
        symbol->name = decl.name;
        symbol->kind = Symbol::Kind::Class;
        symbol->type = Type{TypeKind::Named, decl.name, &decl};
        symbol->decl = &decl;
        declare(scope, std::move(symbol), decl.span);
        break;
    }

    case DeclKind::Namespace: {
        auto symbol = std::make_unique<Symbol>();
        symbol->name = decl.name;
        symbol->kind = Symbol::Kind::Namespace;
        symbol->decl = &decl;
        declare(scope, std::move(symbol), decl.span);
        break;
    }

    case DeclKind::Var:
    case DeclKind::VarBlock:
        for (const auto& item : decl.vars) {
            for (const auto& name : item.names) {
                auto symbol = std::make_unique<Symbol>();
                symbol->name = name;
                symbol->kind = Symbol::Kind::Variable;
                symbol->decl = &decl;
                symbol->isConst = hasAttribute(decl, "const");
                symbol->typeNode = item.type.get();
                if (item.type) {
                    symbol->type = convertType(scope, item.type.get());
                }
                model_.variables[&item].push_back(declare(scope, std::move(symbol), decl.span));
            }
        }
        break;

    case DeclKind::Extern:
        for (const auto& member : decl.members) {
            registerDecl(scope, *member);
        }
        break;

    case DeclKind::CompilerCall:
        break;
    }
}

void Analyzer::checkDecl(Scope* scope, const Decl& decl) {
    switch (decl.kind) {
    case DeclKind::Function:
    case DeclKind::Oper:
        checkFunction(scope, decl);
        break;
    case DeclKind::Class:
    case DeclKind::Object:
    case DeclKind::Form:
        checkClass(scope, decl);
        break;
    case DeclKind::Namespace: {
        Scope* nested = pushScope(scope);
        for (const auto& member : decl.members) {
            registerDecl(nested, *member);
        }
        for (const auto& member : decl.members) {
            checkDecl(nested, *member);
        }
        break;
    }
    case DeclKind::Var:
    case DeclKind::VarBlock:
        checkVarDecl(scope, decl);
        break;
    case DeclKind::Extern:
    case DeclKind::CompilerCall:
        break;
    }
}

void Analyzer::checkFunction(Scope* scope, const Decl& decl) {
    Type firstReturn{TypeKind::Void, "void", nullptr};

    // Pattern parameters bypass ordinary function-body checking.
    if (decl.kind == DeclKind::Oper && !decl.signature.empty()) {
        model_.declTypes[&decl] = firstReturn;
        return;
    }

    for (const auto& variant : decl.variants) {
        Scope* functionScope = pushScope(scope);

        for (const auto& param : variant.params) {
            bindArrayLengths(functionScope, param.type.get());
            if (param.name.empty()) {
                continue;
            }
            auto symbol = std::make_unique<Symbol>();
            symbol->name = param.name;
            symbol->kind = Symbol::Kind::Parameter;
            symbol->decl = &decl;
            symbol->typeNode = param.type.get();
            if (param.type) {
                symbol->type = convertType(functionScope, param.type.get());
            }
            declare(functionScope, std::move(symbol), param.span);
        }

        Type returnType{TypeKind::Void, "void", nullptr};
        if (variant.ret && !variant.ret->types.empty()) {
            bindArrayLengths(functionScope, variant.ret->types[0].get());
            returnType = convertType(functionScope, variant.ret->types[0].get());
            firstReturn = returnType;

            if (!variant.ret->name.empty()) {
                auto symbol = std::make_unique<Symbol>();
                symbol->name = variant.ret->name;
                symbol->kind = Symbol::Kind::ReturnField;
                symbol->type = returnType;
                declare(functionScope, std::move(symbol), variant.span);
            }

            if (variant.ret->types[0]->kind == AstTypeKind::Union) {
                for (const auto& field : variant.ret->types[0]->fields) {
                    auto symbol = std::make_unique<Symbol>();
                    symbol->name = field.first;
                    symbol->kind = Symbol::Kind::ReturnField;
                    symbol->type = convertType(functionScope, field.second.get());
                    declare(functionScope, std::move(symbol), variant.span);
                }
            }
        }

        const Type previousReturn = currentReturnType_;
        const bool previousNamed = hasNamedResult_;
        currentReturnType_ = returnType;
        hasNamedResult_ = variant.ret && (!variant.ret->name.empty() || !variant.ret->named.empty());
        if (variant.contractCond) {
            checkExpr(functionScope, *variant.contractCond);
        }
        checkBlock(functionScope, variant.body);
        if (!variant.defaultBody.empty()) {
            checkBlock(functionScope, variant.defaultBody);
        }
        currentReturnType_ = previousReturn;
        hasNamedResult_ = previousNamed;
    }

    model_.declTypes[&decl] = firstReturn;
}

void Analyzer::checkRecordLayouts() {
    // A depth of zero marks a record on the current by-value path. A completed
    // record caches its height so the limit is independent of declaration order.
    constexpr unsigned maxDepth = 128;
    std::unordered_map<const Decl*, unsigned> heights;
    const auto visit = [&](auto&& self, const Decl& decl, unsigned depth) -> unsigned {
        if (depth > maxDepth) {
            diagnostics_.error(Stage::Sema, 3, 3, "record layout exceeds 128 levels", decl.span);
            return 0;
        }
        if (const auto known = heights.find(&decl); known != heights.end()) {
            if (known->second == 0) {
                diagnostics_.error(Stage::Sema, 3, 3, "recursive by-value field in '" + decl.name + "'", decl.span);
            }
            return known->second;
        }
        heights.emplace(&decl, 0);
        unsigned height = 1;
        for (const auto& member : decl.members) {
            for (const auto& item : member->vars) {
                const TypeNode* field = item.type.get();
                while (field && field->kind == AstTypeKind::Array && model_.arrayLengths.contains(field)) {
                    field = field->element.get();
                }
                if (!field || field->kind != AstTypeKind::Named) {
                    continue;
                }
                const Type type = convertType(global_, field);
                if (type.kind != TypeKind::Named || !type.decl) {
                    continue;
                }
                const unsigned child = self(self, *type.decl, depth + 1);
                if (child == 0) {
                    return 0;
                }
                if (child >= maxDepth) {
                    diagnostics_.error(Stage::Sema, 3, 3, "record layout exceeds 128 levels", item.span);
                    return 0;
                }
                height = std::max(height, child + 1);
            }
        }
        heights[&decl] = height;
        return height;
    };
    for (const auto& decl : module_.decls) {
        if ((decl->kind == DeclKind::Class || decl->kind == DeclKind::Object || decl->kind == DeclKind::Form) &&
            !visit(visit, *decl, 1)) {
            return;
        }
    }
}

void Analyzer::checkClass(Scope* scope, const Decl& decl) {
    model_.declTypes[&decl] = Type{TypeKind::Named, decl.name, &decl};

    Scope* classScope = pushScope(scope);

    auto thisSymbol = std::make_unique<Symbol>();
    thisSymbol->name = "this";
    thisSymbol->kind = Symbol::Kind::Parameter;
    thisSymbol->decl = &decl;
    thisSymbol->type = Type{TypeKind::Named, decl.name, &decl};
    classScope->symbols.emplace("this", std::move(thisSymbol));

    for (const auto& member : decl.members) {
        registerDecl(classScope, *member);
    }
    for (const auto& member : decl.members) {
        checkDecl(classScope, *member);
    }
}

void Analyzer::checkVarDecl(Scope* scope, const Decl& decl) {
    for (const auto& item : decl.vars) {
        bindArrayLengths(scope, item.type.get());
        if (item.init && item.init->kind == ExprKind::InitList && !item.init->args.empty() &&
            (!item.type || isAutoType(item.type.get()))) {
            diagnostics_.error(Stage::Sema, 3, 2, "a nonempty initializer list needs an explicit array type",
                               item.init->span);
        }
        if (item.init) {
            checkExpr(scope, *item.init);
        }

        if (item.type && item.init) {
            const Type declared = convertType(scope, item.type.get());
            const Type actual = model_.exprTypes[item.init.get()];
            if (!declared.isUnknownLike() && !actual.isUnknownLike() && !sameType(declared, actual) &&
                !acceptsNull(declared, actual) && !(declared.isNumeric() && actual.isNumeric()) &&
                !(declared.kind == TypeKind::Bool && actual.kind == TypeKind::Int) &&
                !(declared.kind == TypeKind::Array && actual.kind == TypeKind::Array)) {
                diagnostics_.error(Stage::Sema, 3, 1,
                                   "cannot initialize '" + std::string(typeName(declared)) + "' with '" +
                                       typeName(actual) + "'",
                                   item.init->span);
            }
        }
    }
}

void Analyzer::checkBlock(Scope* scope, const std::vector<StmtPtr>& body) {
    Scope* inner = pushScope(scope);
    for (const auto& stmt : body) {
        checkStmt(inner, *stmt);
    }
}

namespace {

bool returnsFromLambda(const std::vector<StmtPtr>& body) {
    for (const auto& stmt : body) {
        switch (stmt->kind) {
        case StmtKind::Return:
            return true;
        case StmtKind::Break:
        case StmtKind::Continue:
            return false;
        case StmtKind::Block:
            if (returnsFromLambda(stmt->body)) {
                return true;
            }
            break;
        case StmtKind::If:
            if (returnsFromLambda(stmt->body) && returnsFromLambda(stmt->elseBody)) {
                return true;
            }
            break;
        case StmtKind::Match:
            if (!stmt->matchArms.empty() && !stmt->matchArms.back().cond &&
                std::all_of(stmt->matchArms.begin(), stmt->matchArms.end(), [](const MatchArm& arm) {
                    return returnsFromLambda(arm.body);
                })) {
                return true;
            }
            break;
        default:
            break;
        }
    }
    return false;
}

} // namespace

void Analyzer::checkStmt(Scope* scope, const Stmt& stmt) {
    switch (stmt.kind) {
    case StmtKind::Empty:
        break;
    case StmtKind::Break:
    case StmtKind::Continue:
        if (lambdaReturns_ && loopDepth_ == 0) {
            diagnostics_.error(Stage::Sema, 4, 3, "lambda loop control requires a loop inside the lambda", stmt.span);
        }
        break;

    case StmtKind::Expr:
        if (stmt.expr) {
            checkExpr(scope, *stmt.expr, false, true);
        }
        break;

    case StmtKind::Var:
        if (stmt.decl) {
            checkVarStatement(scope, stmt);
        }
        break;

    case StmtKind::Return: {
        if (lambdaReturns_) {
            const Type type = stmt.expr ? checkExpr(scope, *stmt.expr) : Type{TypeKind::Void, "void", nullptr};
            lambdaReturns_->emplace_back(&stmt, type);
            break;
        }
        const Type& wanted = currentReturnType_;
        const bool wantedKnown = !wanted.isUnknownLike();
        if (stmt.expr) {
            const Type actual = checkExpr(scope, *stmt.expr);
            if (wantedKnown) {
                if (wanted.kind == TypeKind::Void && wanted.name != "sout") {
                    diagnostics_.error(Stage::Sema, 3, 1, "cannot return a value from void function", stmt.span);
                } else if (wanted.kind != TypeKind::Void && !actual.isUnknownLike() && !sameType(wanted, actual) &&
                           !acceptsNull(wanted, actual) && !(wanted.isNumeric() && actual.isNumeric())) {
                    diagnostics_.error(Stage::Sema, 3, 1,
                                       "cannot return '" + typeName(actual) + "' from function returning '" +
                                           typeName(wanted) + "'",
                                       stmt.span);
                }
            }
        } else if (wantedKnown && wanted.kind != TypeKind::Void && !hasNamedResult_) {
            diagnostics_.error(Stage::Sema, 3, 1,
                               "missing return value in function returning '" + typeName(wanted) + "'", stmt.span);
        }
        break;
    }

    case StmtKind::If:
        if (stmt.cond) {
            checkExpr(scope, *stmt.cond);
        }
        checkBlock(scope, stmt.body);
        if (!stmt.elseBody.empty()) {
            checkBlock(scope, stmt.elseBody);
        }
        break;

    case StmtKind::Match: {
        const Type subject = stmt.expr ? checkExpr(scope, *stmt.expr) : Type{};
        if (subject.kind == TypeKind::Void && subject.name != "sout") {
            diagnostics_.error(Stage::Sema, 6, 1, "match needs a subject value", stmt.expr->span);
        }
        Scope* matchScope = pushScope(scope);
        auto symbol = std::make_unique<Symbol>();
        symbol->name = stmt.matchVar;
        symbol->type = subject;
        model_.matchBindings[&stmt] = declare(matchScope, std::move(symbol), stmt.span);
        for (const auto& arm : stmt.matchArms) {
            if (arm.cond) {
                const Type guard = checkExpr(matchScope, *arm.cond);
                if (!guard.isUnknownLike() && !guard.isNumeric() &&
                    !(guard.kind == TypeKind::Void && guard.name == "sout") && guard.kind != TypeKind::Bool &&
                    guard.kind != TypeKind::Char && guard.kind != TypeKind::String && guard.kind != TypeKind::Pointer) {
                    diagnostics_.error(Stage::Sema, 6, 2, "match guard must be scalar", arm.cond->span);
                }
            }
            checkBlock(matchScope, arm.body);
        }
        break;
    }

    case StmtKind::While:
        if (stmt.cond) {
            checkExpr(scope, *stmt.cond);
        }
        ++loopDepth_;
        checkBlock(scope, stmt.body);
        --loopDepth_;
        break;

    case StmtKind::ForRange: {
        Scope* loopScope = pushScope(scope);
        Type variableType{TypeKind::Int, "int", nullptr};
        for (const Expr* operand : {stmt.rangeStart.get(), stmt.rangeEnd.get(), stmt.step.get()}) {
            if (!operand) {
                continue;
            }
            const Type type = checkExpr(scope, *operand);
            if (!type.isUnknownLike() && !type.isNumeric() && !(type.kind == TypeKind::Void && type.name == "sout")) {
                const bool isStep = operand == stmt.step.get();
                diagnostics_.error(Stage::Sema, 5, isStep ? 2 : 1,
                                   isStep ? "Unknown step parameter." : "range bounds must be numeric", operand->span);
            }
            if (type.kind == TypeKind::Float) {
                variableType = Type{TypeKind::Float, "double", nullptr};
            } else if (variableType.kind == TypeKind::Int && type.kind == TypeKind::Int) {
                if (type.name == "u64" || type.name == "usize" || type.name == "size_t") {
                    variableType.name = "u64";
                } else if (variableType.name != "u64" &&
                           (type.name == "i64" || type.name == "nint" || type.name == "isize" ||
                            type.name == "ssize_t" || type.name == "u32")) {
                    variableType.name = "i64";
                }
            }
        }
        if (stmt.step) {
            const auto literal = rangeStepLiteral(*stmt.step);
            if (literal && (*literal <= 0 || !std::isfinite(*literal))) {
                diagnostics_.error(Stage::Sema, 5, 3, "range step must be positive and finite", stmt.step->span);
            }
        }
        if (!stmt.rangeStartOp.empty() && !stmt.rangeOp.empty() && stmt.rangeStartOp.front() == stmt.rangeOp.front()) {
            diagnostics_.error(Stage::Sema, 5, 4, "range bounds must point in opposite directions", stmt.span);
        }
        auto symbol = std::make_unique<Symbol>();
        symbol->name = stmt.rangeVar;
        symbol->kind = Symbol::Kind::Variable;
        symbol->type = variableType;
        declare(loopScope, std::move(symbol), stmt.span);

        ++loopDepth_;
        checkBlock(loopScope, stmt.body);
        --loopDepth_;
        break;
    }

    case StmtKind::ForC: {
        Scope* loopScope = pushScope(scope);
        if (stmt.init) {
            checkStmt(loopScope, *stmt.init);
        }
        if (stmt.cond) {
            checkExpr(loopScope, *stmt.cond);
        }
        if (stmt.step) {
            checkExpr(loopScope, *stmt.step);
        }
        ++loopDepth_;
        checkBlock(loopScope, stmt.body);
        --loopDepth_;
        break;
    }

    case StmtKind::Block:
        checkBlock(scope, stmt.body);
        break;
    }
}

void Analyzer::bindArrayLengths(Scope* scope, const TypeNode* type) {
    for (; type; type = type->element.get()) {
        if (type->kind != AstTypeKind::Array || !type->size) {
            continue;
        }
        const Expr* length = type->size.get();
        if (length->kind == ExprKind::Name && !length->path.empty()) {
            const auto* symbol = lookup(scope, length->path.back());
            if (!symbol || !symbol->decl || symbol->kind != Symbol::Kind::Variable) {
                continue;
            }
            for (const auto& item : symbol->decl->vars) {
                if (std::find(item.names.begin(), item.names.end(), symbol->name) != item.names.end()) {
                    length = item.init.get();
                    break;
                }
            }
        }
        if (length && length->kind == ExprKind::IntLiteral) {
            const auto count = integerBits(length->text);
            if (count && *count <= std::numeric_limits<int>::max()) {
                model_.arrayLengths[type] = static_cast<int>(*count);
            } else {
                diagnostics_.error(Stage::Sema, 2, 5, "fixed array length exceeds the supported range", type->size->span);
            }
        }
    }
}

void Analyzer::checkVarStatement(Scope* scope, const Stmt& stmt) {
    const Decl& decl = *stmt.decl;
    for (const auto& item : decl.vars) {
        bindArrayLengths(scope, item.type.get());
        if (item.init && item.init->kind == ExprKind::InitList && !item.init->args.empty() &&
            (!item.type || isAutoType(item.type.get()))) {
            diagnostics_.error(Stage::Sema, 3, 2, "a nonempty initializer list needs an explicit array type",
                               item.init->span);
        }
        if (item.init) {
            checkExpr(scope, *item.init);
        }
        // Each item becomes visible after its initializer, before the next item.
        for (const auto& name : item.names) {
            auto symbol = std::make_unique<Symbol>();
            symbol->name = name;
            symbol->kind = Symbol::Kind::Variable;
            symbol->decl = &decl;
            symbol->isConst = hasAttribute(decl, "const");
            symbol->typeNode = item.type.get();
            if (item.type && !isAutoType(item.type.get())) {
                symbol->type = convertType(scope, item.type.get());
            } else if (item.init) {
                symbol->type = model_.exprTypes[item.init.get()];
            }
            model_.variables[&item].push_back(declare(scope, std::move(symbol), item.span));
        }
    }
}

void Analyzer::checkMutation(const Expr& target) {
    if (target.kind == ExprKind::Member && target.text == "." && target.rhs && target.rhs->text == "this") {
        diagnostics_.error(Stage::Sema, 2, 4, "'.this' is a read-only expression", target.span);
        return;
    }
    const Expr* root = &target;
    while ((root->kind == ExprKind::Index || root->kind == ExprKind::Member) && root->lhs) {
        const auto type = model_.exprTypes.find(root->lhs.get());
        // The address itself may be constant while the pointed-to value is mutable.
        if (type != model_.exprTypes.end() &&
            (type->second.kind == TypeKind::Pointer || type->second.kind == TypeKind::String)) {
            return;
        }
        root = root->lhs.get();
    }
    const auto it = model_.references.find(root);
    if (it != model_.references.end() && it->second && it->second->isConst) {
        diagnostics_.error(Stage::Sema, 2, 2, "cannot assign to constant '" + it->second->name + "'", target.span);
    }
}

Type Analyzer::checkExpr(Scope* scope, const Expr& expr, bool asCallee, bool discardValue) {
    Type result{TypeKind::Unknown, "?", nullptr};

    switch (expr.kind) {
    case ExprKind::IntLiteral:
        result = Type{TypeKind::Int, expr.integerWidth == 64 ? "i64" : "int", nullptr};
        break;
    case ExprKind::FloatLiteral:
        result = Type{TypeKind::Float, "float", nullptr};
        break;
    case ExprKind::BoolLiteral:
        result = Type{TypeKind::Bool, "bool", nullptr};
        break;
    case ExprKind::CharLiteral:
        result = Type{TypeKind::Char, "char", nullptr};
        break;
    case ExprKind::Argumentation:
    case ExprKind::StringLiteral:
        result = Type{TypeKind::String, "string", nullptr};
        break;

    case ExprKind::Name: {
        if (expr.path.empty()) {
            break;
        }
        std::string name = expr.path.front();
        for (std::size_t index = 1; index < expr.path.size(); ++index) {
            name += "::" + expr.path[index];
        }
        Symbol* symbol = lookup(scope, name);
        if (!symbol && asCallee && expr.path.size() > 1) {
            symbol = lookup(scope, expr.path.back());
        }
        if (symbol) {
            model_.references[&expr] = symbol;
            result = symbol->type;
        } else if (name == "auto" || name == "later" || name == "this" || name == "null") {
            result = Type{name == "null" ? TypeKind::Pointer : TypeKind::Auto, name, nullptr};
        } else if (name == "err" || name == "now" || name == "len" || name == "length" || name == "kill" ||
                   name == "sizeof") {
            result = Type{TypeKind::Auto, name, nullptr};
        } else if (asCallee) {
            // The backend may still resolve an unbound callee.
            result = Type{TypeKind::Auto, name, nullptr};
        } else {
            diagnostics_.warn(Stage::Sema, 2, 1, "unknown name '" + name + "' (WIP implicit auto)", expr.span);
            result = Type{TypeKind::Auto, name, nullptr};
        }
        break;
    }

    case ExprKind::Unary: {
        const Type operand = expr.lhs ? checkExpr(scope, *expr.lhs) : Type{};
        if (expr.lhs && (expr.text == "++" || expr.text == "--")) {
            checkMutation(*expr.lhs);
        }
        if (expr.text == "&") {
            result = Type{TypeKind::Pointer, operand.name + "*", nullptr};
        } else {
            result = expr.text == "!" ? Type{TypeKind::Bool, "bool", nullptr} : operand;
        }
        break;
    }

    case ExprKind::Binary: {
        if (expr.text == "->" || expr.text == "?->") {
            (void)(expr.lhs ? checkExpr(scope, *expr.lhs) : Type{});
            std::string tn = expr.rhs ? expr.rhs->text : "auto";
            if (tn == "char*") {
                result = Type{TypeKind::String, "string", nullptr};
            } else if (!tn.empty() && tn.back() == '*') {
                result = Type{TypeKind::Pointer, tn, nullptr};
            } else if (tn == "bool") {
                result = Type{TypeKind::Bool, "bool", nullptr};
            } else if (tn == "char") {
                result = Type{TypeKind::Char, "char", nullptr};
            } else if (tn == "string") {
                result = Type{TypeKind::String, "string", nullptr};
            } else if (tn == "float" || tn == "double" || tn == "f32" || tn == "f64") {
                result = Type{TypeKind::Float, tn, nullptr};
            } else if (tn == "void") {
                result = Type{TypeKind::Void, "void", nullptr};
            } else if (tn == "auto" || tn == "later") {
                result = Type{TypeKind::Auto, tn, nullptr};
            } else {
                result = Type{TypeKind::Int, tn, nullptr};
            }
            break;
        }
        const Type left = expr.lhs ? checkExpr(scope, *expr.lhs) : Type{};
        const Type right = expr.rhs ? checkExpr(scope, *expr.rhs) : Type{};

        if (expr.text == "==" || expr.text == "!=" || expr.text == "<" || expr.text == "<=" || expr.text == ">" ||
            expr.text == ">=" || expr.text == "&&" || expr.text == "||") {
            result = Type{TypeKind::Bool, "bool", nullptr};
        } else if ((expr.text == "+" || expr.text == "-") &&
                   ((left.kind == TypeKind::Pointer || left.kind == TypeKind::String) && right.isNumeric())) {
            result = left;
        } else if (expr.text == "+" && left.isNumeric() &&
                   (right.kind == TypeKind::Pointer || right.kind == TypeKind::String)) {
            result = right;
        } else if (expr.text == "+" && (left.kind == TypeKind::String || right.kind == TypeKind::String)) {
            result = Type{TypeKind::String, "string", nullptr};
        } else if (left.isNumeric() || right.isNumeric()) {
            result = commonNumeric(left, right);
        } else {
            result = Type{TypeKind::Int, "int", nullptr};
        }
        break;
    }

    case ExprKind::Assign: {
        if (expr.lhs) {
            const Type left = checkExpr(scope, *expr.lhs);
            checkMutation(*expr.lhs);
            if (expr.rhs) {
                const Type right = checkExpr(scope, *expr.rhs);
                const bool ptrArith = (expr.text == "+=" || expr.text == "-=") &&
                                      (left.kind == TypeKind::Pointer || left.kind == TypeKind::String) &&
                                      right.isNumeric();
                const bool intLiteralToInt =
                    left.kind == TypeKind::Int && right.kind == TypeKind::Int && expr.rhs->kind == ExprKind::IntLiteral;
                if (!ptrArith && !intLiteralToInt && !left.isUnknownLike() && !right.isUnknownLike() &&
                    !acceptsNull(left, right) && !sameType(left, right)) {
                    diagnostics_.error(Stage::Sema, 2, 3,
                                       "cannot assign '" + typeName(right) + "' to '" + typeName(left) + "'",
                                       expr.span);
                }
            }
            result = left;
        }
        break;
    }

    case ExprKind::Conditional: {
        if (expr.lhs) {
            checkExpr(scope, *expr.lhs);
        }
        const Type thenType = expr.rhs ? checkExpr(scope, *expr.rhs) : Type{};
        const Type elseType = expr.third ? checkExpr(scope, *expr.third) : Type{};
        result = thenType.kind != TypeKind::Unknown ? thenType : elseType;
        break;
    }

    case ExprKind::Call: {
        const std::string calleeName = (expr.lhs && expr.lhs->kind == ExprKind::Name && !expr.lhs->path.empty())
                                           ? expr.lhs->path.front()
                                           : std::string{};
        const Type callee = expr.lhs ? checkExpr(scope, *expr.lhs, true) : Type{};
        if (calleeName == "sizeof" && expr.args.size() == 1 && expr.args[0] && expr.args[0]->kind == ExprKind::Name) {
        } else {
            for (const auto& arg : expr.args) {
                checkExpr(scope, *arg);
            }
        }
        result = callee.isUnknownLike() ? Type{TypeKind::Auto, "auto", nullptr} : callee;
        break;
    }

    case ExprKind::Member: {
        const Type base = expr.lhs ? checkExpr(scope, *expr.lhs) : Type{};
        result = Type{TypeKind::Auto, "auto", nullptr};
        const std::string field = expr.rhs ? expr.rhs->text : std::string{};
        if (expr.text == "." && field == "this") {
            result = base;
            break;
        }
        const bool record = base.kind == TypeKind::Named && base.decl != nullptr;
        bool found = false;
        if (record && !field.empty()) {
            for (const auto& member : base.decl->members) {
                if (member->kind != DeclKind::Var && member->kind != DeclKind::VarBlock) {
                    continue;
                }
                for (const auto& item : member->vars) {
                    bool match = false;
                    for (const auto& n : item.names) {
                        if (n == field) {
                            match = true;
                            break;
                        }
                    }
                    if (!match) {
                        continue;
                    }
                    if (item.type) {
                        result = convertType(scope, item.type.get());
                    } else if (item.init) {
                        auto it2 = model_.exprTypes.find(item.init.get());
                        if (it2 != model_.exprTypes.end()) {
                            result = it2->second;
                        }
                    }
                    found = true;
                    break;
                }
                if (found) {
                    break;
                }
            }
            if (!found) {
                for (const auto& member : base.decl->members) {
                    if ((member->kind == DeclKind::Function || member->kind == DeclKind::Oper) &&
                        member->name == field && !member->variants.empty()) {
                        found = true;
                        const auto& v = member->variants[0];
                        if (v.ret && !v.ret->types.empty()) {
                            result = convertType(scope, v.ret->types[0].get());
                        } else {
                            result = Type{TypeKind::Void, "void", nullptr};
                        }
                        break;
                    }
                }
            }
        }
        // Methods receive their own call diagnostics. Legacy terminal queries
        // also allow width and height on a scalar result.
        if (!asCallee && !found && (record || base.isNumeric() || base.kind == TypeKind::Bool ||
                                    base.kind == TypeKind::Char) && field != "width" && field != "height") {
            diagnostics_.error(Stage::Sema, 3, 4, "type '" + typeName(base) + "' has no field '" + field + "'", expr.span);
        }
        break;
    }

    case ExprKind::Index:
        if (expr.lhs) {
            checkExpr(scope, *expr.lhs);
        }
        if (expr.rhs) {
            checkExpr(scope, *expr.rhs);
        }
        result = Type{TypeKind::Auto, "auto", nullptr};
        break;

    case ExprKind::Postfix:
        if (expr.lhs) {
            result = checkExpr(scope, *expr.lhs);
            checkMutation(*expr.lhs);
        }
        break;

    case ExprKind::InitList:
        for (const auto& arg : expr.args) {
            checkExpr(scope, *arg);
        }
        result = Type{TypeKind::Array, "array", nullptr};
        break;

    case ExprKind::Instance:
        if (expr.rhs) {
            result = checkExpr(scope, *expr.rhs);
        }
        break;

    case ExprKind::BlockExpr:
        checkBlock(scope, expr.stmts);
        result = Type{TypeKind::Auto, "auto", nullptr};
        break;

    case ExprKind::Lambda: {
        if (asCallee) {
            diagnostics_.error(Stage::Sema, 4, 5, "lambda expressions evaluate to a value or void directly", expr.span);
        }
        if (currentReturnType_.kind == TypeKind::Unknown && !lambdaReturns_) {
            diagnostics_.error(Stage::Sema, 4, 4, "a lambda expression requires a function body", expr.span);
        }
        std::vector<std::pair<const Stmt*, Type>> returns;
        auto* outerReturns = lambdaReturns_;
        const int outerLoopDepth = loopDepth_;
        lambdaReturns_ = &returns;
        loopDepth_ = 0;
        checkBlock(scope, expr.stmts);
        loopDepth_ = outerLoopDepth;
        lambdaReturns_ = outerReturns;

        result = Type{TypeKind::Void, "void", nullptr};
        if (!returns.empty()) {
            result = returns.front().second;
        }
        for (const auto& [stmt, type] : returns) {
            if (sameType(result, type)) {
                continue;
            }
            if (result.isNumeric() && type.isNumeric()) {
                result = commonNumeric(result, type);
            } else if (result.isUnknownLike()) {
                result = type;
            } else if (!type.isUnknownLike()) {
                diagnostics_.error(Stage::Sema, 4, 1, "inconsistent lambda return types", stmt->span);
            }
        }
        if (result.kind == TypeKind::Void && result.name == "void") {
            if (!discardValue) {
                diagnostics_.error(Stage::Sema, 4, 6, "a void lambda requires a statement context", expr.span);
            }
        } else if (!returnsFromLambda(expr.stmts)) {
            diagnostics_.error(Stage::Sema, 4, 2, "a value-producing lambda must return on every path", expr.span);
        }
        break;
    }

    case ExprKind::CompilerCall:
        for (const auto& arg : expr.args) {
            checkExpr(scope, *arg);
        }
        result = Type{TypeKind::Auto, "auto", nullptr};
        break;

    case ExprKind::NamedArg:
        if (expr.rhs) {
            result = checkExpr(scope, *expr.rhs);
        }
        break;
    }

    model_.exprTypes[&expr] = result;
    return result;
}

Type Analyzer::convertType(Scope* scope, const TypeNode* type) const {
    if (type == nullptr) {
        return Type{TypeKind::Auto, "auto", nullptr};
    }

    switch (type->kind) {
    case AstTypeKind::Named: {
        const std::string name = type->name.empty() ? std::string("auto") : type->name.back();
        Type builtin;
        if (isBuiltinTypeName(name, builtin)) {
            return builtin;
        }
        Symbol* symbol = lookup(scope, name);
        if (symbol && symbol->kind == Symbol::Kind::Class) {
            return Type{TypeKind::Named, name, symbol->decl};
        }
        if (symbol && symbol->kind == Symbol::Kind::Type) {
            return symbol->type;
        }
        return Type{TypeKind::Named, name, nullptr};
    }
    case AstTypeKind::Pointer: {
        const Type element = convertType(scope, type->element.get());
        if (element.kind == TypeKind::Char) {
            return Type{TypeKind::String, "string", nullptr};
        }
        // Keep the element name so indexing can scale by sizeof(T).
        return Type{TypeKind::Pointer, element.name + "*", nullptr};
    }
    case AstTypeKind::Reference:
        return convertType(scope, type->element.get());
    case AstTypeKind::Array:
        return Type{TypeKind::Array, "array", nullptr};
    case AstTypeKind::Bracket: {
        // The fixed-type marker `[T]` currently uses the underlying scalar type.
        diagnostics_.warn(
            Stage::Sema, 3, 0,
            "syntax '[T]' is a fixed-type marker and may be removed in future; prefer explicit fixed type", type->span);
        if (type->element && type->element->kind == AstTypeKind::Named && !type->element->name.empty()) {
            const std::string name = type->element->name.back();
            Type builtin;
            if (isBuiltinTypeName(name, builtin)) {
                return builtin;
            }
        }
        if (type->element) {
            return convertType(scope, type->element.get());
        }
        return Type{TypeKind::Unknown, "unknown", nullptr};
    }
    case AstTypeKind::Slice:
        return Type{TypeKind::Array, "array", nullptr};
    case AstTypeKind::Union:
        return Type{TypeKind::Unknown, "union", nullptr};
    }
    return Type{};
}

bool Analyzer::isNumeric(const Type& type) const {
    return type.isNumeric();
}

Type Analyzer::commonNumeric(const Type& a, const Type& b) const {
    if (!a.isNumeric() || !b.isNumeric()) {
        return Type{TypeKind::Unknown, "?", nullptr};
    }
    if (sameType(a, b)) {
        return a;
    }
    if (a.kind == TypeKind::Float || b.kind == TypeKind::Float) {
        if (a.kind != b.kind) {
            return a.kind == TypeKind::Float ? a : b;
        }
        return Type{TypeKind::Float, "f64", nullptr};
    }
    const int aWidth = intBitsForName(a.name);
    const int bWidth = intBitsForName(b.name);
    if (aWidth != bWidth) {
        return aWidth > bWidth ? a : b;
    }
    // At equal widths keep an unsigned operand's range for loop bounds.
    const auto isUnsigned = [](const Type& type) { return type.name.starts_with('u') || type.name == "size_t"; };
    return Type{TypeKind::Int, (isUnsigned(a) || isUnsigned(b) ? "u" : "i") + std::to_string(aWidth), nullptr};
}

} // namespace nlang
