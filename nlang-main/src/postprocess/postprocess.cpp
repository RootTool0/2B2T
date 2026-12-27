// --==:: N Language. ::==--
// Module: N -> Compiler -> PostProcessing

#include "nlang/postprocess/postprocess.h"
#include "nlang/llvm/passes.h"
#include "nlang/llvm/verify.h"

#include <algorithm>

namespace nlang {
namespace {

bool binaryWithConstant(LLVMValueRef value, LLVMOpcode op) {
    return LLVMIsABinaryOperator(value) && LLVMGetInstructionOpcode(value) == op &&
           LLVMIsAConstantInt(LLVMGetOperand(value, 1));
}

// After inlining and unrolling, two consecutive updates of a loop variable
// can share their input. For f(x) = ax+b, g(y) = cy+d, compute g(f(x)) as
// (ac)x + (bc+d) alongside f(x). All arithmetic wraps at the original width.
void shortenRecurrence(LLVMBuilderRef builder, LLVMValueRef phi, LLVMValueRef update) {
    if (binaryWithConstant(update, LLVMAnd)) {
        update = LLVMGetOperand(update, 0);
    }
    if (!binaryWithConstant(update, LLVMAdd)) {
        return;
    }
    const auto product = LLVMGetOperand(update, 0);
    if (!binaryWithConstant(product, LLVMMul) || LLVMGetNextUse(LLVMGetFirstUse(product))) {
        return;
    }
    const auto first = LLVMGetOperand(product, 0);
    if (!binaryWithConstant(first, LLVMAdd) || !LLVMGetNextUse(LLVMGetFirstUse(first))) {
        return;
    }
    const auto firstProduct = LLVMGetOperand(first, 0);
    if (!binaryWithConstant(firstProduct, LLVMMul) || LLVMGetOperand(firstProduct, 0) != phi) {
        return;
    }

    LLVMPositionBuilderBefore(builder, update);
    const auto factor = LLVMGetOperand(product, 1);
    const auto scale = LLVMBuildMul(builder, LLVMGetOperand(firstProduct, 1), factor, "");
    const auto shift = LLVMBuildMul(builder, LLVMGetOperand(first, 1), factor, "");
    const auto offset = LLVMBuildAdd(builder, shift, LLVMGetOperand(update, 1), "");
    const auto scaled = LLVMBuildMul(builder, phi, scale, "step.mul");
    const auto next = LLVMBuildAdd(builder, scaled, offset, "step.add");
    LLVMReplaceAllUsesWith(update, next);
    LLVMInstructionEraseFromParent(update);
    LLVMInstructionEraseFromParent(product);
}

void shortenIntegerRecurrences(LLVMModuleRef module) {
    const auto builder = LLVMCreateBuilderInContext(LLVMGetModuleContext(module));
    for (auto fn = LLVMGetFirstFunction(module); fn; fn = LLVMGetNextFunction(fn)) {
        for (auto block = LLVMGetFirstBasicBlock(fn); block; block = LLVMGetNextBasicBlock(block)) {
            for (auto phi = LLVMGetFirstInstruction(block); phi && LLVMIsAPHINode(phi);
                 phi = LLVMGetNextInstruction(phi)) {
                if (LLVMGetTypeKind(LLVMTypeOf(phi)) != LLVMIntegerTypeKind) {
                    continue;
                }
                for (unsigned i = 0; i < LLVMCountIncoming(phi); ++i) {
                    if (LLVMGetIncomingBlock(phi, i) == block) {
                        shortenRecurrence(builder, phi, LLVMGetIncomingValue(phi, i));
                    }
                }
            }
        }
    }
    LLVMDisposeBuilder(builder);
}

} // namespace

bool runPostProcessing(LLVMModuleRef module, LLVMTargetMachineRef targetMachine, int optimizationLevel,
                       std::string& error) {
    if (optimizationLevel < 0 || optimizationLevel > 4) {
        error = "optimization level must be between 0 and 4";
        return false;
    }
    std::string pipeline;
    if (optimizationLevel > 0) {
        pipeline = "default<O" + std::to_string(std::min(optimizationLevel, 3)) + ">";
        if (optimizationLevel == 4) {
            pipeline += ",function(loop-unroll-full)";
        }
    }
    if (!runVerifiedPasses(module, targetMachine, pipeline, error)) {
        return false;
    }
    if (optimizationLevel != 4) {
        return true;
    }
    shortenIntegerRecurrences(module);
    return verifyLlvmModule(module, error);
}

} // namespace nlang
