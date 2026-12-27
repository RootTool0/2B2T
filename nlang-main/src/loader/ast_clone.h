// --==:: N Language. ::==--
// Module: N -> Compiler -> Core -> Loader -> AST clone

#pragma once

#include "nlang/ast/ast.h"

#include <memory>
#include <vector>

namespace nlang::template_detail {

inline TypePtr clone(const TypeNode& source);
inline ExprPtr clone(const Expr& source);
inline StmtPtr clone(const Stmt& source);
inline DeclPtr clone(const Decl& source);

template <class Node>
std::unique_ptr<Node> copyNode(const std::unique_ptr<Node>& source) {
    return source ? clone(*source) : nullptr;
}

template <class Node>
std::vector<std::unique_ptr<Node>> copyNodes(const std::vector<std::unique_ptr<Node>>& source) {
    std::vector<std::unique_ptr<Node>> result;
    result.reserve(source.size());
    for (const auto& element : source) {
        result.push_back(copyNode(element));
    }
    return result;
}

inline std::vector<Decorator> copyDecorators(const std::vector<Decorator>& source) {
    std::vector<Decorator> result;
    result.reserve(source.size());
    for (const auto& value : source) {
        result.push_back({value.span, value.name, value.field, copyNodes(value.args)});
    }
    return result;
}

inline TypePtr clone(const TypeNode& source) {
    auto result = std::make_unique<TypeNode>();
    result->kind = source.kind;
    result->span = source.span;
    result->name = source.name;
    result->typeArgs = copyNodes(source.typeArgs);
    result->element = copyNode(source.element);
    result->size = copyNode(source.size);
    for (const auto& [name, type] : source.fields) {
        result->fields.emplace_back(name, copyNode(type));
    }
    result->strong = source.strong;
    result->variadicLimit = source.variadicLimit;
    return result;
}

inline ExprPtr clone(const Expr& source) {
    auto result = std::make_unique<Expr>();
    result->kind = source.kind;
    result->span = source.span;
    result->text = source.text;
    result->integerWidth = source.integerWidth;
    result->path = source.path;
    result->typeArgs = copyNodes(source.typeArgs);
    result->targetType = copyNode(source.targetType);
    result->args = copyNodes(source.args);
    result->lhs = copyNode(source.lhs);
    result->rhs = copyNode(source.rhs);
    result->third = copyNode(source.third);
    result->stmts = copyNodes(source.stmts);
    result->flag = source.flag;
    result->decorators = copyDecorators(source.decorators);
    return result;
}

inline StmtPtr clone(const Stmt& source) {
    auto result = std::make_unique<Stmt>();
    result->kind = source.kind;
    result->span = source.span;
    result->expr = copyNode(source.expr);
    result->cond = copyNode(source.cond);
    result->step = copyNode(source.step);
    result->rangeStart = copyNode(source.rangeStart);
    result->rangeEnd = copyNode(source.rangeEnd);
    result->decl = copyNode(source.decl);
    result->body = copyNodes(source.body);
    result->elseBody = copyNodes(source.elseBody);
    for (const auto& arm : source.matchArms) {
        result->matchArms.push_back({arm.span, copyNode(arm.cond), copyNodes(arm.body)});
    }
    result->matchVar = source.matchVar;
    result->rangeStartOp = source.rangeStartOp;
    result->rangeOp = source.rangeOp;
    result->rangeVar = source.rangeVar;
    result->init = copyNode(source.init);
    return result;
}

inline FunctionVariant copyVariant(const FunctionVariant& variant) {
    FunctionVariant result;
    result.span = variant.span;
    for (const auto& param : variant.params) {
        result.params.push_back({param.span, param.name, copyNode(param.type), copyNode(param.defaultValue),
                                 copyNode(param.count), param.save, param.isThis});
    }
    if (variant.ret) {
        auto& ret = result.ret.emplace();
        ret.span = variant.ret->span;
        ret.name = variant.ret->name;
        ret.types = copyNodes(variant.ret->types);
        for (const auto& [name, type] : variant.ret->named) {
            ret.named.push_back({name, copyNode(type)});
        }
    }
    result.body = copyNodes(variant.body);
    result.hasBody = variant.hasBody;
    result.contractCond = copyNode(variant.contractCond);
    result.defaultBody = copyNodes(variant.defaultBody);
    result.decorators = copyDecorators(variant.decorators);
    return result;
}

inline DeclPtr clone(const Decl& source) {
    auto result = std::make_unique<Decl>();
    result->kind = source.kind;
    result->span = source.span;
    result->name = source.name;
    result->baseName = source.baseName;
    result->templateParams = source.templateParams;
    result->decorators = copyDecorators(source.decorators);
    result->visibility = source.visibility;
    result->attributes = source.attributes;
    result->type = copyNode(source.type);
    result->typeExpression = copyNode(source.typeExpression);
    result->init = copyNode(source.init);
    for (const auto& item : source.vars) {
        result->vars.push_back({item.span, item.names, copyNode(item.type), copyNode(item.init)});
    }
    for (const auto& variant : source.variants) {
        result->variants.push_back(copyVariant(variant));
    }
    result->members = copyNodes(source.members);
    result->stmts = copyNodes(source.stmts);
    result->args = copyNodes(source.args);
    result->value = copyNode(source.value);
    result->signature = source.signature;
    result->operSymbol = source.operSymbol;
    result->library = source.library;
    result->externalName = source.externalName;
    result->origin = source.origin;
    result->modulePrivate = source.modulePrivate;
    result->critical = source.critical;
    return result;
}

} // namespace nlang::template_detail
