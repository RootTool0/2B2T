// --==:: N Language. ::==--
// Module: N -> Compiler -> Core -> MIR

#include "nlang/mir/mir.h"
#include "nlang/common/literal.h"

#include <cmath>
#include <cstdio>
#include <algorithm>
#include <limits>
#include <string>

namespace nlang {
namespace {

// Keep the node and its source span. Semantic information is keyed by its address.
void foldTo(Expr& expr, ExprKind kind, std::string text) {
    expr.kind = kind;
    expr.text = std::move(text);
    expr.integerWidth = expr.rhs ? std::max(expr.lhs->integerWidth, expr.rhs->integerWidth) : expr.lhs->integerWidth;
    expr.lhs.reset();
    expr.rhs.reset();
}

void makeInt(Expr& expr, long long value) {
    foldTo(expr, ExprKind::IntLiteral, std::to_string(value));
}

void makeBool(Expr& expr, bool value) {
    foldTo(expr, ExprKind::BoolLiteral, value ? "true" : "false");
}

void makeFloat(Expr& expr, double value) {
    char buffer[64] = {};
    std::snprintf(buffer, sizeof(buffer), "%.17g", value);
    foldTo(expr, ExprKind::FloatLiteral, buffer);
}

bool intValue(const Expr& expr, long long& out) {
    if (expr.kind != ExprKind::IntLiteral) {
        return false;
    }
    out = parseIntLiteral(expr.text);
    return true;
}

bool floatValue(const Expr& expr, double& out) {
    if (expr.kind != ExprKind::FloatLiteral) {
        return false;
    }
    out = parseFloatLiteral(expr.text);
    return true;
}

bool boolValue(const Expr& expr, bool& out) {
    if (expr.kind != ExprKind::BoolLiteral) {
        return false;
    }
    out = expr.text == "true";
    return true;
}

void foldBlock(std::vector<StmtPtr>& body, MirStats& stats);

void foldExpr(ExprPtr& expr, MirStats& stats) {
    if (!expr) {
        return;
    }
    for (auto& arg : expr->args) {
        foldExpr(arg, stats);
    }
    foldExpr(expr->lhs, stats);
    foldExpr(expr->rhs, stats);
    foldExpr(expr->third, stats);
    foldBlock(expr->stmts, stats);

    if (expr->kind == ExprKind::Unary && expr->lhs) {
        long long iv = 0;
        bool bv = false;
        if (intValue(*expr->lhs, iv)) {
            if (expr->text == "-") {
                makeInt(*expr, -static_cast<unsigned long long>(iv));
                ++stats.folded;
                return;
            }
            if (expr->text == "~") {
                makeInt(*expr, ~iv);
                ++stats.folded;
                return;
            }
            if (expr->text == "!") {
                makeBool(*expr, iv == 0);
                ++stats.folded;
                return;
            }
        } else if (boolValue(*expr->lhs, bv) && expr->text == "!") {
            makeBool(*expr, !bv);
            ++stats.folded;
            return;
        }
        return;
    }

    if (expr->kind != ExprKind::Binary || !expr->lhs || !expr->rhs) {
        return;
    }
    const std::string& op = expr->text;

    long long a = 0;
    long long b = 0;
    if (intValue(*expr->lhs, a) && intValue(*expr->rhs, b)) {
        const bool canDivide = b != 0 && !(a == std::numeric_limits<long long>::min() && b == -1);
        const auto ua = static_cast<unsigned long long>(a);
        const auto ub = static_cast<unsigned long long>(b);
        if (op == "+") {
            makeInt(*expr, static_cast<long long>(ua + ub));
        } else if (op == "-") {
            makeInt(*expr, static_cast<long long>(ua - ub));
        } else if (op == "*") {
            makeInt(*expr, static_cast<long long>(ua * ub));
        } else if (op == "&") {
            makeInt(*expr, a & b);
        } else if (op == "|") {
            makeInt(*expr, a | b);
        } else if (op == "^") {
            makeInt(*expr, a ^ b);
        } else if (op == "/" && canDivide) {
            makeInt(*expr, a / b);
        } else if (op == "%" && canDivide) {
            makeInt(*expr, a % b);
        } else if (op == "<<" && b >= 0 && b < 64) {
            makeInt(*expr, static_cast<long long>(ua << ub));
        } else if (op == ">>" && b >= 0 && b < 64) {
            makeInt(*expr, a >> b);
        } else if (op == "==") {
            makeBool(*expr, a == b);
        } else if (op == "!=") {
            makeBool(*expr, a != b);
        } else if (op == "<") {
            makeBool(*expr, a < b);
        } else if (op == "<=") {
            makeBool(*expr, a <= b);
        } else if (op == ">") {
            makeBool(*expr, a > b);
        } else if (op == ">=") {
            makeBool(*expr, a >= b);
        } else if (op == "&&") {
            makeBool(*expr, a != 0 && b != 0);
        } else if (op == "||") {
            makeBool(*expr, a != 0 || b != 0);
        } else {
            return;
        }
        ++stats.folded;
        return;
    }

    bool ba = false;
    bool bb = false;
    if (boolValue(*expr->lhs, ba) && boolValue(*expr->rhs, bb)) {
        if (op == "&&") {
            makeBool(*expr, ba && bb);
        } else if (op == "||") {
            makeBool(*expr, ba || bb);
        } else if (op == "==") {
            makeBool(*expr, ba == bb);
        } else if (op == "!=") {
            makeBool(*expr, ba != bb);
        } else {
            return;
        }
        ++stats.folded;
        return;
    }

    double da = 0.0;
    double db = 0.0;
    const bool la = floatValue(*expr->lhs, da) || (intValue(*expr->lhs, b) && (da = static_cast<double>(b), true));
    const bool lb = floatValue(*expr->rhs, db) || (intValue(*expr->rhs, b) && (db = static_cast<double>(b), true));
    if (la && lb && (expr->lhs->kind == ExprKind::FloatLiteral || expr->rhs->kind == ExprKind::FloatLiteral)) {
        if (op == "+") {
            makeFloat(*expr, da + db);
        } else if (op == "-") {
            makeFloat(*expr, da - db);
        } else if (op == "*") {
            makeFloat(*expr, da * db);
        } else if (op == "/" && db != 0.0) {
            makeFloat(*expr, da / db);
        } else {
            return;
        }
        ++stats.folded;
    }
}

bool literalTruth(const Expr& expr, bool& out) {
    if (boolValue(expr, out)) {
        return true;
    }
    long long iv = 0;
    if (intValue(expr, iv)) {
        out = iv != 0;
        return true;
    }
    return false;
}

void foldStmt(Stmt& stmt, MirStats& stats);

void foldStmt(Stmt& stmt, MirStats& stats) {
    switch (stmt.kind) {
    case StmtKind::Expr:
    case StmtKind::Return:
        foldExpr(stmt.expr, stats);
        break;
    case StmtKind::Var:
        if (stmt.decl) {
            for (auto& item : stmt.decl->vars) {
                foldExpr(item.init, stats);
            }
        }
        break;
    case StmtKind::If: {
        foldExpr(stmt.cond, stats);
        foldBlock(stmt.body, stats);
        foldBlock(stmt.elseBody, stats);
        bool truth = false;
        if (stmt.cond && literalTruth(*stmt.cond, truth)) {
            auto block = std::make_unique<Stmt>();
            block->kind = StmtKind::Block;
            block->span = stmt.span;
            block->body = truth ? std::move(stmt.body) : std::move(stmt.elseBody);
            stmt = std::move(*block);
            ++stats.simplifiedBranches;
        }
        break;
    }
    case StmtKind::While: {
        foldExpr(stmt.cond, stats);
        foldBlock(stmt.body, stats);
        bool truth = false;
        if (stmt.cond && literalTruth(*stmt.cond, truth) && !truth) {
            stmt.kind = StmtKind::Empty;
            stmt.cond.reset();
            stmt.body.clear();
            ++stats.simplifiedBranches;
        }
        break;
    }
    case StmtKind::ForRange:
        foldExpr(stmt.rangeStart, stats);
        foldExpr(stmt.rangeEnd, stats);
        foldExpr(stmt.step, stats);
        foldBlock(stmt.body, stats);
        break;
    case StmtKind::Match:
        foldExpr(stmt.expr, stats);
        for (auto& arm : stmt.matchArms) {
            foldExpr(arm.cond, stats);
            foldBlock(arm.body, stats);
        }
        break;
    case StmtKind::ForC:
        if (stmt.init) {
            foldStmt(*stmt.init, stats);
        }
        foldExpr(stmt.cond, stats);
        foldExpr(stmt.step, stats);
        foldBlock(stmt.body, stats);
        break;
    case StmtKind::Block:
        foldBlock(stmt.body, stats);
        break;
    default:
        break;
    }
}

void foldBlock(std::vector<StmtPtr>& body, MirStats& stats) {
    bool terminated = false;
    std::vector<StmtPtr> kept;
    kept.reserve(body.size());
    for (auto& stmt : body) {
        if (!stmt) {
            continue;
        }
        if (terminated) {
            ++stats.deadStatements;
            continue;
        }
        foldStmt(*stmt, stats);
        if (stmt->kind == StmtKind::Return || stmt->kind == StmtKind::Break || stmt->kind == StmtKind::Continue) {
            terminated = true;
        }
        kept.push_back(std::move(stmt));
    }
    body = std::move(kept);
}

void foldDecl(Decl& decl, MirStats& stats) {
    for (auto& variant : decl.variants) {
        foldBlock(variant.body, stats);
    }
    for (auto& item : decl.vars) {
        foldExpr(item.init, stats);
    }
    for (auto& member : decl.members) {
        if (member) {
            foldDecl(*member, stats);
        }
    }
}

} // namespace

MirStats optimizeModule(Module& module) {
    MirStats stats;
    for (auto& decl : module.decls) {
        if (decl) {
            foldDecl(*decl, stats);
        }
    }
    return stats;
}

} // namespace nlang
