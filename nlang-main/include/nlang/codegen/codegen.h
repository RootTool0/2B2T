// --==:: N Language. ::==--
// Module: N -> Compiler -> Backend -> Codegen

#pragma once

#include "nlang/ast/ast.h"
#include "nlang/common/diagnostics.h"
#include "nlang/common/source.h"
#include "nlang/sema/sema.h"

#include <cstddef>
#include <cstdint>
#include <llvm-c/Core.h>
#include <llvm-c/TargetMachine.h>

#include <functional>
#include <memory>
#include <string>
#include <tuple>
#include <unordered_map>
#include <vector>

namespace nlang {

class Codegen {
public:
    Codegen(const Module& module, const SemanticModel& model, const SourceManager& sources, SourceId source,
            Diagnostics& diagnostics);
    ~Codegen();

    Codegen(const Codegen&) = delete;
    Codegen& operator=(const Codegen&) = delete;

    // Builds the LLVM module. Returns false when diagnostics were reported.
    bool generate(bool internalizeImports = false);

    LLVMModuleRef module() const {
        return llvmModule_;
    }

    LLVMTargetMachineRef targetMachine() const {
        return targetMachine_;
    }

    const std::vector<std::string>& externLibraries() const {
        return externLibraries_;
    }

    // True when the image is just `main` with no globals (safe to pack tightly).
    bool isTrivialImage() const;

    // Guards can be removed when all calls satisfy the contract at compile time.
    struct ContractGuard {
        LLVMValueRef function = nullptr;
        LLVMValueRef branch = nullptr;
        LLVMBasicBlockRef failBlock = nullptr;
        LLVMBasicBlockRef bodyBlock = nullptr;
        const FunctionVariant* variant = nullptr;
    };

    void specializeContractGuards();

    void setOptimizationLevel(int level) {
        optLevel_ = level;
    }

    void setTargetTriple(std::string triple);

    bool emitIR(const std::string& path, std::string& error);
    bool emitObject(const std::string& path, std::string& error);

private:
    struct FunctionInfo {
        LLVMValueRef value = nullptr;
        LLVMTypeRef type = nullptr;
        const Decl* decl = nullptr;
        std::size_t paramCount = 0;
        std::size_t minParamCount = 0; // Excludes parameters with defaults.
        std::size_t variantIndex = 0;
    };

    struct Local {
        LLVMValueRef alloca = nullptr;
        Type type;
        LLVMTypeRef pointee = nullptr;
    };

    struct Scope {
        Scope* parent = nullptr;
        std::unordered_map<std::string, Local> locals;
    };

    LLVMTypeRef llvmType(const TypeNode* type, bool requireKnown = false) const;
    int arrayLength(const TypeNode* type) const;
    LLVMTypeRef llvmType(const Type& type) const;

    void predeclareFunctions();
    LLVMTypeRef functionReturnType(const FunctionVariant& variant) const;
    void predeclareExterns();
    LLVMValueRef globalInitializer(const Expr& expr, LLVMTypeRef type);
    void emitGlobals();
    bool emitFunction(const Decl& decl, const std::string& key = {}, const Decl* ownerDecl = nullptr);
    bool emitVariant(const Decl& decl, const FunctionVariant& variant, LLVMValueRef function, LLVMTypeRef functionType,
                     const Decl* ownerDecl = nullptr);

    bool emitBlock(const std::vector<StmtPtr>& body);
    void emitReturn(LLVMValueRef value = nullptr);
    bool emitStmt(const Stmt& stmt);
    bool emitVarStmt(const Stmt& stmt);

    LLVMValueRef emitExpr(const Expr& expr);
    LLVMValueRef emitAllocation(LLVMValueRef bytes, LLVMValueRef valid,
                                const std::function<void(LLVMValueRef)>& initialize);
    LLVMValueRef emitRepeatedByte(LLVMValueRef byte, LLVMValueRef count);
    LLVMValueRef emitStringConcat(LLVMValueRef lhs, LLVMValueRef rhs);
    void initializeLaterField(LLVMValueRef address);
    LLVMValueRef emitBinary(const Expr& expr, LLVMValueRef lhs, LLVMValueRef rhs);
    LLVMValueRef emitAssign(const Expr& expr);
    LLVMValueRef emitUpdate(const Expr& expr);
    LLVMValueRef emitCompoundAssign(const Expr& expr, LLVMValueRef target, LLVMTypeRef targetType, LLVMValueRef rhs);
    LLVMValueRef emitCall(const Expr& expr);
    LLVMValueRef emitAtomicCall(const std::string& symbol, const std::vector<LLVMValueRef>& args);
    LLVMValueRef coerceIndex(LLVMValueRef value, const Expr* expression);
    bool coerceCallArguments(LLVMTypeRef type, std::vector<LLVMValueRef>& args, SourceSpan span);
    LLVMValueRef emitName(const Expr& expr);
    LLVMValueRef emitLambda(const Expr& expr);
    LLVMValueRef emitAddressOf(const Expr& expr, LLVMTypeRef* storageType = nullptr);
    Type pointerSemantic(const TypeNode* type) const;
    LLVMTypeRef llvmTypeByName(const std::string& name) const;
    LLVMTypeRef elementTypeOf(const Type& type) const;
    LLVMTypeRef pointeeType(const TypeNode* type) const;
    LLVMValueRef elementPointer(const Expr& expr, LLVMValueRef index, LLVMTypeRef& elementType);

    LLVMValueRef coerce(LLVMValueRef value, LLVMTypeRef target);
    LLVMValueRef toBool(LLVMValueRef value);

    LLVMValueRef createEntryAlloca(const std::string& name, LLVMTypeRef type);
    void zeroInitializeLocal(LLVMValueRef storage);
    void emitArrayInitializer(LLVMValueRef address, LLVMTypeRef type, const Expr& expr);
    LLVMValueRef storeValue(LLVMValueRef value, LLVMValueRef address, LLVMTypeRef type, SourceSpan span);
    Local* lookupLocal(const std::string& name);
    void declareLocal(const std::string& name, LLVMValueRef alloca, const Type& type, LLVMTypeRef pointee = nullptr);

    void pushScope();
    void popScope();
    void pushLoop(LLVMBasicBlockRef breakTarget, LLVMBasicBlockRef continueTarget);
    void popLoop();

    bool terminated() const;
    LLVMValueRef stderrStream();
    void error(const SourceSpan& span, std::uint32_t section, std::uint32_t code, std::string message);

    const Module& module_;
    const SemanticModel& model_;
    const SourceManager& sources_;
    SourceId source_;
    Diagnostics& diagnostics_;

    LLVMContextRef context_ = nullptr;
    LLVMModuleRef llvmModule_ = nullptr;
    LLVMBuilderRef builder_ = nullptr;
    LLVMTargetMachineRef targetMachine_ = nullptr;
    LLVMBasicBlockRef entryBlock_ = nullptr;
    std::vector<std::string> externLibraries_;

    std::unordered_map<std::string, std::vector<FunctionInfo>> functions_;
    std::unordered_map<std::string, LLVMValueRef> globals_;
    // `const var X = <literal>` folds to a constant instead of a global.
    std::unordered_map<std::string, LLVMValueRef> constantValues_;
    std::unordered_map<std::string, Type> globalTypes_;
    // LLVM opaque pointers do not carry an element type for indexing.
    std::unordered_map<const Expr*, LLVMTypeRef> pointees_;
    std::unordered_map<const Decl*, LLVMValueRef> globalAllocas_;

    std::vector<std::unique_ptr<Scope>> scopes_;
    Scope* currentScope_ = nullptr;

    struct LoopTarget {
        LLVMBasicBlockRef breakTarget;
        LLVMBasicBlockRef continueTarget;
    };

    std::vector<LoopTarget> loops_;

    struct LambdaTarget {
        LLVMBasicBlockRef exit;
        LLVMValueRef result;
        LLVMTypeRef type;
    };

    LambdaTarget* lambdaTarget_ = nullptr;

    struct FieldInfo {
        unsigned index = 0;
        LLVMTypeRef type = nullptr;
        LLVMTypeRef structType = nullptr;
        LLVMValueRef base = nullptr;
        LLVMTypeRef pointee = nullptr;
    };

    LLVMTypeRef llvmStructType(const Decl& decl) const;
    bool resolveField(const Type& baseType, const std::string& name, FieldInfo& out) const;
    bool memberPointer(const Expr& memberExpr, FieldInfo& out, LLVMValueRef& ptr);
    bool implicitFieldPointer(const std::string& name, FieldInfo& out, LLVMValueRef& ptr);

    int optLevel_ = 0;
    std::string targetTriple_;
    std::vector<ContractGuard> contractGuards_;
    mutable std::unordered_map<const Decl*, LLVMTypeRef> structTypes_;

    LLVMValueRef currentFunction_ = nullptr;
    LLVMTypeRef currentReturnType_ = nullptr;
    std::string currentReturnName_;
    LLVMValueRef currentResult_ = nullptr;
    LLVMValueRef currentError_ = nullptr;
    const Decl* currentOwnerDecl_ = nullptr;
    std::vector<std::tuple<LLVMValueRef, LLVMValueRef, LLVMTypeRef>> currentSaveStores_; // (global, localAlloca, type)
    std::size_t errorsAtStart_ = 0;
};

} // namespace nlang
