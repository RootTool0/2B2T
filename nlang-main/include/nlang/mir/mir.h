// --==:: N Language. ::==--
// Module: N -> Compiler -> Core -> MIR

#pragma once

#include "nlang/ast/ast.h"

namespace nlang {

struct MirStats {
    unsigned folded = 0;
    unsigned deadStatements = 0;
    unsigned simplifiedBranches = 0;
};

// Optimizes the AST in place after semantic analysis.
MirStats optimizeModule(Module& module);

} // namespace nlang
