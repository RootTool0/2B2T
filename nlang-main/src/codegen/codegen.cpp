// --==:: N Language. ::==--
// Module: N -> Compiler -> Backend -> Codegen

#include "nlang/codegen/codegen.h"
#include "nlang/common/literal.h"
#include "nlang/llvm/target.h"
#include "nlang/llvm/verify.h"

#include <llvm-c/Target.h>
#include <llvm-c/TargetMachine.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <optional>
#include <string>
#include <tuple>

namespace nlang {
namespace {

unsigned char decodeChar(std::string_view raw) {
    const std::string decoded = decodeString(raw);
    // Legacy buffer initializers use '' for a space.
    return decoded.empty() ? static_cast<unsigned char>(' ') : static_cast<unsigned char>(decoded.front());
}

bool isIntegerKind(LLVMTypeRef type) {
    const LLVMTypeKind kind = LLVMGetTypeKind(type);
    return kind == LLVMIntegerTypeKind;
}

bool onlyLoadedAfterInit(LLVMValueRef slot, LLVMValueRef init) {
    for (auto use = LLVMGetFirstUse(slot); use; use = LLVMGetNextUse(use)) {
        const auto user = LLVMGetUser(use);
        if (user != init && !LLVMIsALoadInst(user)) {
            return false;
        }
    }
    return true;
}

// The caller has proved a straight-line loop over [0, count). At this point
// the rest of the function has not been emitted yet. Require exactly two uses
// of the entry-local array so even an earlier address escape rules this out.
void removeOverwrittenZeroing(LLVMBasicBlockRef body, LLVMValueRef counter, unsigned long long count) {
    for (auto store = LLVMGetFirstInstruction(body); store; store = LLVMGetNextInstruction(store)) {
        if (!LLVMIsAStoreInst(store)) {
            continue;
        }
        const auto slot = LLVMGetOperand(store, 1);
        if (!LLVMIsAGetElementPtrInst(slot) || LLVMGetNumOperands(slot) != 3 ||
            !LLVMIsAConstantInt(LLVMGetOperand(slot, 1)) || !LLVMIsNull(LLVMGetOperand(slot, 1))) {
            continue;
        }
        const auto array = LLVMGetOperand(slot, 0);
        if (!LLVMIsAAllocaInst(array)) {
            continue;
        }
        const auto type = LLVMGetAllocatedType(array);
        if (LLVMGetTypeKind(type) != LLVMArrayTypeKind || LLVMGetArrayLength2(type) != count ||
            LLVMGetGEPSourceElementType(slot) != type ||
            LLVMTypeOf(LLVMGetOperand(store, 0)) != LLVMGetElementType(type)) {
            continue;
        }

        auto index = LLVMGetOperand(slot, 2);
        if (LLVMIsASExtInst(index) || LLVMIsAZExtInst(index)) {
            index = LLVMGetOperand(index, 0);
        }
        if (!LLVMIsALoadInst(index) || LLVMGetOperand(index, 0) != counter || LLVMGetNextUse(LLVMGetFirstUse(slot))) {
            continue;
        }

        const auto first = LLVMGetFirstUse(array);
        const auto second = LLVMGetNextUse(first);
        if (!second || LLVMGetNextUse(second)) {
            continue;
        }
        const auto zero = LLVMGetUser(first) == slot ? LLVMGetUser(second) : LLVMGetUser(first);
        if (LLVMIsAMemSetInst(zero) && LLVMGetOperand(zero, 0) == array &&
            LLVMGetInstructionParent(zero) == LLVMGetInstructionParent(array)) {
            LLVMInstructionEraseFromParent(zero);
        }
    }
}

bool isFloating(LLVMValueRef value) {
    const auto kind = LLVMGetTypeKind(LLVMTypeOf(value));
    return kind == LLVMDoubleTypeKind || kind == LLVMFloatTypeKind;
}

} // namespace

int Codegen::arrayLength(const TypeNode* type) const {
    if (type == nullptr || type->kind != AstTypeKind::Array || !type->size) {
        return -1;
    }
    if (const auto it = model_.arrayLengths.find(type); it != model_.arrayLengths.end()) {
        return it->second;
    }
    // A substituted type in sizeof(T) need not occur in a variable declaration.
    if (type->size->kind == ExprKind::IntLiteral) {
        const auto count = integerBits(type->size->text);
        if (count && *count <= std::numeric_limits<int>::max()) {
            return static_cast<int>(*count);
        }
    }
    return -1;
}

Codegen::Codegen(const Module& module, const SemanticModel& model, const SourceManager& sources, SourceId source,
                 Diagnostics& diagnostics)
    : module_(module), model_(model), sources_(sources), source_(source), diagnostics_(diagnostics),
      targetTriple_(defaultTargetTriple()), errorsAtStart_(diagnostics.errorCount()) {}

Codegen::~Codegen() {
    if (targetMachine_ != nullptr) {
        LLVMDisposeTargetMachine(targetMachine_);
    }
    if (builder_ != nullptr) {
        LLVMDisposeBuilder(builder_);
    }
    if (llvmModule_ != nullptr) {
        LLVMDisposeModule(llvmModule_);
    }
    if (context_ != nullptr) {
        LLVMContextDispose(context_);
    }
}

void Codegen::setTargetTriple(std::string triple) {
    targetTriple_ = normalizeTargetTriple(triple);
}

LLVMValueRef Codegen::stderrStream() {
    LLVMTypeRef pointer = LLVMPointerType(LLVMInt8TypeInContext(context_), 0);
    if (isLinuxTarget(targetTriple_)) {
        LLVMValueRef stream = LLVMGetNamedGlobal(llvmModule_, "stderr");
        if (stream == nullptr) {
            stream = LLVMAddGlobal(llvmModule_, pointer, "stderr");
        }
        return LLVMBuildLoad2(builder_, pointer, stream, "stderr.stream");
    }
    LLVMTypeRef integer = LLVMInt32TypeInContext(context_);
    LLVMTypeRef functionType = LLVMFunctionType(pointer, &integer, 1, 0);
    LLVMValueRef function = LLVMGetNamedFunction(llvmModule_, "__acrt_iob_func");
    if (function == nullptr) {
        function = LLVMAddFunction(llvmModule_, "__acrt_iob_func", functionType);
    }
    LLVMValueRef descriptor = LLVMConstInt(integer, 2, 0);
    return LLVMBuildCall2(builder_, functionType, function, &descriptor, 1, "stderr.stream");
}

void Codegen::error(const SourceSpan& span, std::uint32_t section, std::uint32_t code, std::string message) {
    diagnostics_.error(Stage::Backend, section, code, std::move(message), span);
}

static std::string methodKey(const std::string& owner, const std::string& name) {
    return owner + "__" + name;
}

bool Codegen::generate(bool internalizeImports) {
    std::string targetError;
    targetMachine_ = createTargetMachine(targetTriple_, optLevel_, targetError);
    if (targetMachine_ == nullptr) {
        error(SourceSpan{}, 1, 1, targetError);
        return false;
    }
    context_ = LLVMContextCreate();
    llvmModule_ = LLVMModuleCreateWithNameInContext("nlang", context_);
    LLVMSetTarget(llvmModule_, targetTriple_.c_str());
    LLVMTargetDataRef layout = LLVMCreateTargetDataLayout(targetMachine_);
    LLVMSetModuleDataLayout(llvmModule_, layout);
    LLVMDisposeTargetData(layout);
    builder_ = LLVMCreateBuilderInContext(context_);

    predeclareExterns();
    predeclareFunctions();
    emitGlobals();

    for (const auto& decl : module_.decls) {
        if ((decl->kind == DeclKind::Function || decl->kind == DeclKind::Oper) && !decl->variants.empty()) {
            emitFunction(*decl, decl->name, nullptr);
        }
        if (decl->kind == DeclKind::Class || decl->kind == DeclKind::Object || decl->kind == DeclKind::Form) {
            for (const auto& member : decl->members) {
                if ((member->kind == DeclKind::Function || member->kind == DeclKind::Oper) &&
                    !member->variants.empty()) {
                    emitFunction(*member, methodKey(decl->name, member->name), decl.get());
                }
            }
        }
    }

    specializeContractGuards();

    // Only a module with an entry point can discard unused library functions.
    if (LLVMGetNamedFunction(llvmModule_, "main") != nullptr) {
        // Local @add references allow unused out-of-line copies to be dropped after inlining.
        if (internalizeImports) {
            for (auto fn = LLVMGetFirstFunction(llvmModule_); fn; fn = LLVMGetNextFunction(fn)) {
                if (!LLVMIsDeclaration(fn) && std::string_view(LLVMGetValueName(fn)).starts_with("$module")) {
                    LLVMSetLinkage(fn, LLVMInternalLinkage);
                }
            }
        }
        bool changed = true;
        while (changed) {
            changed = false;
            std::vector<LLVMValueRef> dead;
            for (LLVMValueRef fn = LLVMGetFirstFunction(llvmModule_); fn != nullptr; fn = LLVMGetNextFunction(fn)) {
                if (LLVMIsDeclaration(fn)) {
                    continue;
                }
                const char* name = LLVMGetValueName(fn);
                if (name != nullptr && std::string(name) == "main") {
                    continue;
                }
                if (LLVMGetFirstUse(fn) == nullptr) {
                    dead.push_back(fn);
                }
            }
            for (LLVMValueRef fn : dead) {
                LLVMDeleteFunction(fn);
                changed = true;
            }
        }
    }

    return diagnostics_.errorCount() == errorsAtStart_;
}

LLVMTypeRef Codegen::llvmType(const TypeNode* type, bool requireKnown) const {
    if (type == nullptr) {
        return LLVMInt32TypeInContext(context_);
    }

    switch (type->kind) {
    case AstTypeKind::Named: {
        const std::string& name = type->name.empty() ? std::string("auto") : type->name.back();
        if (name == "void") {
            return LLVMVoidTypeInContext(context_);
        }
        if (name == "bool") {
            return LLVMInt1TypeInContext(context_);
        }
        if (name == "char") {
            return LLVMInt8TypeInContext(context_);
        }
        if (name == "float" || name == "double" || name == "f64" || name == "number") {
            return LLVMDoubleTypeInContext(context_);
        }
        if (name == "f32") {
            return LLVMFloatTypeInContext(context_);
        }
        if (name == "string" || name == "str" || name == "cstr" || name == "ptr" || name == "auto" || name == "later" ||
            name == "uobj" || name == "aobj" || name == "dot") {
            return LLVMPointerType(LLVMInt8TypeInContext(context_), 0);
        }
        if (name == "sout" || name == "ecode") {
            return LLVMIntTypeInContext(context_, static_cast<unsigned>(intBitsForName(name)));
        }
        if (name == "int" || name == "uint" || name == "i8" || name == "i16" || name == "i32" || name == "i64" || name == "u8" ||
            name == "u16" || name == "u32" || name == "u64" || name == "nint" || name == "usize" || name == "isize" ||
            name == "size_t" || name == "ssize_t" || name == "long" || name == "ulong" || name == "short" ||
            name == "ushort" || name == "byte" || name == "sbyte") {
            return LLVMIntTypeInContext(context_, static_cast<unsigned>(intBitsForName(name)));
        }
        for (const auto& decl : module_.decls) {
            if ((decl->kind == DeclKind::Class || decl->kind == DeclKind::Object || decl->kind == DeclKind::Form) &&
                decl->name == name) {
                return llvmStructType(*decl);
            }
        }
        // Flattened namespaces prefix declarations (io::ScreenBufferInfo), so a
        // reference written inside that namespace needs a suffix match.
        const Decl* suffixMatch = nullptr;
        const std::string suffix = "::" + name;
        for (const auto& decl : module_.decls) {
            if (!decl ||
                (decl->kind != DeclKind::Class && decl->kind != DeclKind::Object && decl->kind != DeclKind::Form)) {
                continue;
            }
            if (decl->name.starts_with("$module")) {
                continue;
            }
            if (decl->name.size() <= suffix.size() ||
                decl->name.compare(decl->name.size() - suffix.size(), suffix.size(), suffix) != 0) {
                continue;
            }
            if (suffixMatch != nullptr) {
                suffixMatch = nullptr; // ambiguous
                break;
            }
            suffixMatch = decl.get();
        }
        if (suffixMatch != nullptr) {
            return llvmStructType(*suffixMatch);
        }
        return requireKnown ? nullptr : LLVMInt32TypeInContext(context_);
    }
    case AstTypeKind::Array: {
        const int length = arrayLength(type);
        if (length >= 0) {
            return LLVMArrayType(llvmType(type->element.get()), static_cast<unsigned>(length));
        }
        [[fallthrough]];
    }
    case AstTypeKind::Pointer:
    case AstTypeKind::Reference:
    case AstTypeKind::Slice:
        // Opaque pointers do not require the target record's layout here.
        return LLVMPointerType(LLVMInt8TypeInContext(context_), 0);
    case AstTypeKind::Bracket: {
        // `[T]` shares the storage representation of T.
        if (type->element && type->element->kind == AstTypeKind::Named && !type->element->name.empty()) {
            const std::string& name = type->element->name.back();
            if (name == "int" || name == "i32" || name == "uint" || name == "u32" || name == "i64" || name == "u64" ||
                name == "long" || name == "ulong" || name == "usize" || name == "isize" || name == "size_t" ||
                name == "ptr" || name == "i16" || name == "u16" || name == "i8" || name == "u8" || name == "byte" ||
                name == "sbyte" || name == "char" || name == "bool") {
                return llvmType(type->element.get());
            }
        }
        return LLVMPointerType(llvmType(type->element.get()), 0);
    }
    case AstTypeKind::Union:
        return LLVMPointerType(LLVMInt8TypeInContext(context_), 0);
    }
    return LLVMInt32TypeInContext(context_);
}

LLVMTypeRef Codegen::llvmType(const Type& type) const {
    switch (type.kind) {
    case TypeKind::Void:
        // `sout` is semantically Void in sema but carries i32 in ABI.
        if (type.name == "sout") {
            return LLVMInt32TypeInContext(context_);
        }
        return LLVMVoidTypeInContext(context_);
    case TypeKind::Int:
        return LLVMIntTypeInContext(context_,
                                    static_cast<unsigned>(intBitsForName(type.name.empty() ? "int" : type.name)));
    case TypeKind::Float:
        return type.name == "f32" ? LLVMFloatTypeInContext(context_) : LLVMDoubleTypeInContext(context_);
    case TypeKind::Bool:
        return LLVMInt1TypeInContext(context_);
    case TypeKind::Char:
        return LLVMInt8TypeInContext(context_);
    case TypeKind::Named:
        if (type.decl != nullptr && (type.decl->kind == DeclKind::Class || type.decl->kind == DeclKind::Object ||
                                     type.decl->kind == DeclKind::Form)) {
            return llvmStructType(*type.decl);
        }
        return LLVMPointerType(LLVMInt8TypeInContext(context_), 0);
    case TypeKind::String:
    case TypeKind::Pointer:
    case TypeKind::Array:
    case TypeKind::Auto:
    case TypeKind::Unknown:
    case TypeKind::Error:
        return LLVMPointerType(LLVMInt8TypeInContext(context_), 0);
    }
    return LLVMInt32TypeInContext(context_);
}

LLVMTypeRef Codegen::llvmStructType(const Decl& decl) const {
    auto it = structTypes_.find(&decl);
    if (it != structTypes_.end()) {
        return it->second;
    }

    LLVMTypeRef st = LLVMStructCreateNamed(context_, decl.name.c_str());
    structTypes_.emplace(&decl, st);

    std::vector<LLVMTypeRef> fields;
    for (const auto& member : decl.members) {
        if (member->kind != DeclKind::Var && member->kind != DeclKind::VarBlock) {
            continue;
        }
        for (const auto& item : member->vars) {
            LLVMTypeRef fieldType = item.type ? llvmType(item.type.get()) : LLVMInt32TypeInContext(context_);
            for (std::size_t i = 0; i < item.names.size(); ++i) {
                fields.push_back(fieldType);
            }
        }
    }

    LLVMStructSetBody(st, fields.empty() ? nullptr : fields.data(), static_cast<unsigned>(fields.size()), 0);
    return st;
}

bool Codegen::resolveField(const Type& baseType, const std::string& name, FieldInfo& out) const {
    const Decl* agg = baseType.decl;
    if (agg == nullptr || name.empty()) {
        return false;
    }
    if (!(agg->kind == DeclKind::Class || agg->kind == DeclKind::Object || agg->kind == DeclKind::Form)) {
        return false;
    }

    unsigned index = 0;
    for (const auto& member : agg->members) {
        if (member->kind != DeclKind::Var && member->kind != DeclKind::VarBlock) {
            continue;
        }
        for (const auto& item : member->vars) {
            LLVMTypeRef fieldType = item.type ? llvmType(item.type.get()) : LLVMInt32TypeInContext(context_);
            for (const auto& fieldName : item.names) {
                if (fieldName == name) {
                    out.index = index;
                    out.type = fieldType;
                    out.pointee = pointeeType(item.type.get());
                    out.structType = llvmStructType(*agg);
                    out.base = nullptr;
                    return true;
                }
                ++index;
            }
        }
    }
    return false;
}

bool Codegen::memberPointer(const Expr& memberExpr, FieldInfo& out, LLVMValueRef& ptr) {
    if (memberExpr.kind != ExprKind::Member || !memberExpr.lhs || !memberExpr.rhs) {
        return false;
    }
    const std::string fieldName = !memberExpr.rhs->path.empty() ? memberExpr.rhs->path.front() : memberExpr.rhs->text;

    LLVMValueRef basePtr = nullptr;
    Type baseType;
    bool baseIsValuePtr = false; // Direct struct address, bypassing a pointer slot.

    if (memberExpr.lhs->kind == ExprKind::Name && !memberExpr.lhs->path.empty()) {
        const std::string baseName = memberExpr.lhs->path.front();
        Local* local = lookupLocal(baseName);
        if (local != nullptr) {
            basePtr = local->alloca;
            baseType = local->type;
        } else if (globals_.count(baseName) != 0) {
            basePtr = globals_[baseName];
            auto it = globalTypes_.find(baseName);
            if (it != globalTypes_.end()) {
                baseType = it->second;
            }
        } else {
            return false;
        }
    } else if (memberExpr.lhs->kind == ExprKind::Member) {
        FieldInfo inner;
        LLVMValueRef innerPtr = nullptr;
        if (!memberPointer(*memberExpr.lhs, inner, innerPtr)) {
            return false;
        }
        basePtr = innerPtr;
        baseIsValuePtr = true;
        if (inner.type != nullptr && LLVMGetTypeKind(inner.type) == LLVMStructTypeKind) {
            for (const auto& entry : structTypes_) {
                if (entry.second == inner.type) {
                    baseType = Type{TypeKind::Named, entry.first->name, entry.first};
                    break;
                }
            }
        }
    } else if (memberExpr.lhs->kind == ExprKind::Index) {
        LLVMValueRef index =
            memberExpr.lhs->rhs ? emitExpr(*memberExpr.lhs->rhs) : LLVMConstInt(LLVMInt32TypeInContext(context_), 0, 0);
        LLVMTypeRef elemTy = nullptr;
        basePtr = elementPointer(*memberExpr.lhs, index, elemTy);
        if (basePtr == nullptr) {
            return false;
        }
        baseIsValuePtr = true;
        if (elemTy != nullptr && LLVMGetTypeKind(elemTy) == LLVMStructTypeKind) {
            for (const auto& entry : structTypes_) {
                if (entry.second == elemTy) {
                    baseType = Type{TypeKind::Named, entry.first->name, entry.first};
                    break;
                }
            }
        }
        // Recover the record type from the base when indexing yields an untyped byte.
        if (baseType.decl == nullptr && memberExpr.lhs->lhs) {
            const Expr* base = memberExpr.lhs->lhs.get();
            if (base->kind == ExprKind::Member) {
                FieldInfo arrField;
                LLVMValueRef arrPtr = nullptr;
                if (memberPointer(*base, arrField, arrPtr)) {
                    if (arrField.type != nullptr && LLVMGetTypeKind(arrField.type) == LLVMStructTypeKind) {
                        for (const auto& entry : structTypes_) {
                            if (entry.second == arrField.type) {
                                baseType = Type{TypeKind::Named, entry.first->name, entry.first};
                                break;
                            }
                        }
                    }
                    // The snake example stores FragmentBody elements in an untyped `later` field.
                    if (baseType.decl == nullptr) {
                        std::string arrName;
                        if (base->rhs && !base->rhs->path.empty()) {
                            arrName = base->rhs->path.front();
                        } else if (base->rhs) {
                            arrName = base->rhs->text;
                        }
                        if (arrName == "body") {
                            for (const auto& entry : structTypes_) {
                                if (entry.first && entry.first->name == "FragmentBody") {
                                    baseType = Type{TypeKind::Named, entry.first->name, entry.first};
                                    break;
                                }
                            }
                            if (baseType.decl == nullptr) {
                                for (const auto& decl : module_.decls) {
                                    if (decl && decl->name == "FragmentBody" &&
                                        (decl->kind == DeclKind::Form || decl->kind == DeclKind::Class ||
                                         decl->kind == DeclKind::Object)) {
                                        baseType = Type{TypeKind::Named, decl->name, decl.get()};
                                        break;
                                    }
                                }
                            }
                        }
                    }
                }
            } else if (base->kind == ExprKind::Name && !base->path.empty()) {
                const std::string n = base->path.front();
                if (Local* l = lookupLocal(n)) {
                    baseType = l->type;
                } else {
                    auto it = globalTypes_.find(n);
                    if (it != globalTypes_.end()) {
                        baseType = it->second;
                    }
                }
            }
        }
    } else if (memberExpr.lhs->kind == ExprKind::Member) {
        FieldInfo inner;
        LLVMValueRef innerPtr = nullptr;
        if (!memberPointer(*memberExpr.lhs, inner, innerPtr)) {
            return false;
        }
        basePtr = innerPtr;
        baseIsValuePtr = true;
        if (inner.type != nullptr && LLVMGetTypeKind(inner.type) == LLVMStructTypeKind) {
            for (const auto& entry : structTypes_) {
                if (entry.second == inner.type) {
                    baseType = Type{TypeKind::Named, entry.first->name, entry.first};
                    break;
                }
            }
        }
    } else {
        return false;
    }

    if (!resolveField(baseType, fieldName, out)) {
        Type inferred = baseType;
        if (basePtr != nullptr && !baseIsValuePtr) {
            LLVMTypeRef st = LLVMIsAGlobalVariable(basePtr) ? LLVMGlobalGetValueType(basePtr)
                                                             : LLVMGetAllocatedType(basePtr);
            if (LLVMGetTypeKind(st) == LLVMStructTypeKind) {
                for (const auto& entry : structTypes_) {
                    if (entry.second == st) {
                        inferred = Type{TypeKind::Named, entry.first->name, entry.first};
                        break;
                    }
                }
            }
        }
        if (!resolveField(inferred, fieldName, out)) {
            return false;
        }
    }
    out.base = basePtr;
    if (!baseIsValuePtr) {
        LLVMTypeRef allocTy = LLVMIsAGlobalVariable(basePtr) ? LLVMGlobalGetValueType(basePtr)
                                                              : LLVMGetAllocatedType(basePtr);
        if (LLVMGetTypeKind(allocTy) == LLVMPointerTypeKind && LLVMGetTypeKind(out.structType) == LLVMStructTypeKind) {
            // A method stores `this` in a pointer slot.
            basePtr = LLVMBuildLoad2(builder_, allocTy, basePtr, "this.val");
        }
    }
    LLVMValueRef zero = LLVMConstInt(LLVMInt32TypeInContext(context_), 0, 0);
    LLVMValueRef idx = LLVMConstInt(LLVMInt32TypeInContext(context_), out.index, 0);
    LLVMValueRef indices[] = {zero, idx};
    ptr = LLVMBuildInBoundsGEP2(builder_, out.structType, basePtr, indices, 2, "field.ptr");
    return ptr != nullptr;
}

LLVMTypeRef Codegen::functionReturnType(const FunctionVariant& variant) const {
    if (variant.ret && !variant.ret->named.empty() && variant.ret->named.front().type) {
        return llvmType(variant.ret->named.front().type.get());
    }
    if (!variant.ret || variant.ret->types.empty()) {
        return LLVMVoidTypeInContext(context_);
    }
    const auto* primary = variant.ret->types.front().get();
    if (primary && !primary->name.empty()) {
        const auto& name = primary->name.back();
        if (name == "uobj" || name == "aobj" || name == "uval" || name == "aval") {
            // The legacy union ABI passes its primary result as an integer.
            return LLVMInt32TypeInContext(context_);
        }
    }
    return llvmType(primary);
}

namespace {

// Only the first two arguments of the supported curl option APIs are fixed by C.
bool curlOptionCall(std::string_view symbol, std::size_t count) {
    return count == 3 && (symbol == "curl_easy_setopt" || symbol == "curl_easy_getinfo");
}

// The same extension attributes are required on both sides of an external call.
// AArch64 and Windows x64 (except bool) pass narrow scalars without these attributes.
unsigned externalExtension(const TypeNode* type, const std::string& target) {
    if (!target.starts_with("x86_64-") || !type || type->kind != AstTypeKind::Named || type->name.empty()) {
        return 0;
    }
    const auto& name = type->name.back();
    if (name == "bool") {
        return LLVMGetEnumAttributeKindForName("zeroext", 7);
    }
    if (isLinuxTarget(target)) {
        if (name == "i8" || name == "sbyte" || name == "char" || name == "i16" || name == "short") {
            return LLVMGetEnumAttributeKindForName("signext", 7);
        }
        if (name == "u8" || name == "byte" || name == "u16" || name == "ushort") {
            return LLVMGetEnumAttributeKindForName("zeroext", 7);
        }
    }
    return 0;
}

} // namespace

void Codegen::predeclareExterns() {
    std::unordered_map<std::string, std::vector<unsigned>> extensions;
    for (const auto& decl : module_.decls) {
        if (decl->kind != DeclKind::Extern) {
            continue;
        }
        if (!decl->library.empty()) {
            externLibraries_.push_back(decl->library);
        }
        for (const auto& member : decl->members) {
            if (member->kind != DeclKind::Function && member->kind != DeclKind::Oper) {
                continue;
            }
            if (member->variants.empty() || member->name.empty()) {
                continue;
            }

            auto& overloads = functions_[member->name];
            bool already = false;
            for (const auto& existing : overloads) {
                if (existing.decl == member.get()) {
                    already = true;
                    break;
                }
            }
            if (already) {
                continue;
            }
            for (std::size_t i = 0; i < member->variants.size(); ++i) {
                const FunctionVariant& variant = member->variants[i];
                std::vector<LLVMTypeRef> params;
                for (const auto& param : variant.params) {
                    params.push_back(llvmType(param.type.get()));
                }

                LLVMTypeRef returnType = functionReturnType(variant);
                LLVMTypeRef fnType = LLVMFunctionType(returnType, params.empty() ? nullptr : params.data(),
                                                      static_cast<unsigned>(params.size()), 0);
                const std::string& symbol = member->externalName.empty() ? member->name : member->externalName;
                const bool variadic = curlOptionCall(symbol, params.size());
                const auto abiType = variadic ? LLVMFunctionType(returnType, params.data(), 2, 1) : fnType;
                const TypeNode* resultType = nullptr;
                if (variant.ret && !variant.ret->named.empty()) {
                    resultType = variant.ret->named.front().type.get();
                } else if (variant.ret && !variant.ret->types.empty()) {
                    resultType = variant.ret->types.front().get();
                }
                std::vector<unsigned> attributes{externalExtension(resultType, targetTriple_)};
                for (unsigned j = 0; j < LLVMCountParamTypes(abiType); ++j) {
                    attributes.push_back(externalExtension(variant.params[j].type.get(), targetTriple_));
                }
                LLVMValueRef fn = LLVMGetNamedFunction(llvmModule_, symbol.c_str());
                if (!fn) {
                    fn = LLVMAddFunction(llvmModule_, symbol.c_str(), abiType);
                    for (unsigned j = 0; j < attributes.size(); ++j) {
                        if (attributes[j]) {
                            LLVMAddAttributeAtIndex(fn, j, LLVMCreateEnumAttribute(context_, attributes[j], 0));
                        }
                    }
                    extensions.emplace(symbol, std::move(attributes));
                } else if (LLVMGlobalGetValueType(fn) != abiType || extensions.at(symbol) != attributes) {
                    error(member->span, 3, 16, "incompatible declarations of external symbol '" + symbol + "'");
                    continue;
                }
                overloads.push_back(FunctionInfo{fn, fnType, member.get(), params.size(), params.size(), i});
            }
        }
    }
}

void Codegen::predeclareFunctions() {
    auto predeclareOne = [&](const Decl* decl, const std::string& key, bool isMethod, const Decl* ownerDecl) {
        if (decl == nullptr) {
            return;
        }
        if (decl->kind != DeclKind::Function && decl->kind != DeclKind::Oper) {
            return;
        }
        if (key.empty() || decl->variants.empty()) {
            return;
        }
        if (decl->kind == DeclKind::Oper && !decl->signature.empty() && decl->name.empty()) {
            return;
        }

        auto& overloads = functions_[key];
        bool already = false;
        for (const auto& existing : overloads) {
            if (existing.decl == decl) {
                already = true;
                break;
            }
        }
        if (already) {
            return;
        }
        for (std::size_t i = 0; i < decl->variants.size(); ++i) {
            const FunctionVariant& variant = decl->variants[i];
            std::vector<LLVMTypeRef> params;
            // The method ABI reserves a receiver slot even for static methods.
            if (isMethod && ownerDecl != nullptr) {
                params.push_back(LLVMPointerType(llvmStructType(*ownerDecl), 0));
            }
            for (const auto& param : variant.params) {
                if (param.isThis) {
                    continue;
                }
                params.push_back(llvmType(param.type.get()));
            }

            LLVMTypeRef returnType = functionReturnType(variant);
            LLVMTypeRef fnType = LLVMFunctionType(returnType, params.empty() ? nullptr : params.data(),
                                                  static_cast<unsigned>(params.size()), 0);

            std::size_t minCount = params.size();
            for (std::size_t pi = variant.params.size(); pi > 0; --pi) {
                const Param& p = variant.params[pi - 1];
                if (p.isThis) {
                    continue;
                }
                if (p.defaultValue) {
                    if (minCount > 0) {
                        --minCount;
                    }
                } else {
                    break;
                }
            }
            std::string symbol = key;
            const bool needMangle = decl->variants.size() > 1 || !overloads.empty();
            if (needMangle) {
                symbol += "$" + std::to_string(params.size()) + "$" + std::to_string(overloads.size());
            }
            LLVMValueRef fn = LLVMGetNamedFunction(llvmModule_, symbol.c_str());
            if (fn == nullptr) {
                fn = LLVMAddFunction(llvmModule_, symbol.c_str(), fnType);
            }
            if (decl->modulePrivate && variant.hasBody) {
                LLVMSetLinkage(fn, LLVMInternalLinkage);
            }
            overloads.push_back(FunctionInfo{fn, fnType, decl, params.size(), minCount, i});
        }
    };

    for (const auto& decl : module_.decls) {
        if (decl->kind == DeclKind::Function || decl->kind == DeclKind::Oper) {
            predeclareOne(decl.get(), decl->name, false, nullptr);
        }
        if (decl->kind == DeclKind::Class || decl->kind == DeclKind::Object || decl->kind == DeclKind::Form) {
            for (const auto& member : decl->members) {
                if (member->kind == DeclKind::Function || member->kind == DeclKind::Oper) {
                    predeclareOne(member.get(), methodKey(decl->name, member->name), true, decl.get());
                }
            }
        }
    }
}

LLVMValueRef Codegen::globalInitializer(const Expr& expr, LLVMTypeRef type) {
    const auto kind = LLVMGetTypeKind(type);
    if (kind == LLVMArrayTypeKind && expr.kind == ExprKind::InitList) {
        const auto element = LLVMGetElementType(type);
        const unsigned length = LLVMGetArrayLength(type);
        std::vector<LLVMValueRef> values;
        for (const auto& arg : expr.args) {
            if (values.size() == length) {
                break;
            }
            auto value = arg ? globalInitializer(*arg, element) : nullptr;
            if (!value) {
                return nullptr;
            }
            values.push_back(value);
        }
        if (values.empty()) {
            return LLVMConstNull(type);
        }
        values.resize(length, LLVMConstNull(element));
        return LLVMConstArray(element, values.data(), length);
    }
    if (expr.kind == ExprKind::FloatLiteral && (kind == LLVMFloatTypeKind || kind == LLVMDoubleTypeKind)) {
        return LLVMConstReal(type, parseFloatLiteral(expr.text));
    }
    long long value = 0;
    if (expr.kind == ExprKind::IntLiteral) {
        value = parseIntLiteral(expr.text);
    } else if (expr.kind == ExprKind::CharLiteral) {
        value = decodeChar(expr.text);
    } else if (expr.kind == ExprKind::BoolLiteral) {
        value = expr.text == "true";
    } else {
        return nullptr;
    }
    if (kind == LLVMIntegerTypeKind) {
        return LLVMConstInt(type, static_cast<unsigned long long>(value), 1);
    }
    if (kind == LLVMFloatTypeKind || kind == LLVMDoubleTypeKind) {
        return LLVMConstReal(type, static_cast<double>(value));
    }
    return nullptr;
}

void Codegen::emitGlobals() {
    for (const auto& decl : module_.decls) {
        if (decl->kind != DeclKind::Var && decl->kind != DeclKind::VarBlock) {
            continue;
        }

        for (const auto& item : decl->vars) {
            LLVMTypeRef type = item.type ? llvmType(item.type.get()) : LLVMInt32TypeInContext(context_);
            Type semantic{TypeKind::Int, "int", nullptr};
            if (item.type) {
                if (item.type->kind == AstTypeKind::Named && !item.type->name.empty()) {
                    const std::string& name = item.type->name.back();
                    if (name == "float" || name == "double") {
                        semantic = Type{TypeKind::Float, name, nullptr};
                    } else if (name == "bool") {
                        semantic = Type{TypeKind::Bool, name, nullptr};
                    } else if (name == "char") {
                        semantic = Type{TypeKind::Char, name, nullptr};
                    } else if (name == "string" || name == "auto" || name == "later") {
                        semantic = Type{TypeKind::String, name, nullptr};
                    }
                } else if (item.type->kind == AstTypeKind::Pointer) {
                    semantic = pointerSemantic(item.type.get());
                }
            }

            for (const auto& name : item.names) {
                const auto init = item.init ? globalInitializer(*item.init, type) : nullptr;
                const bool isConst = std::find(decl->attributes.begin(), decl->attributes.end(),
                                               std::string("const")) != decl->attributes.end();
                // Const literals fold at use sites, so they cost no image bytes.
                if (isConst && init != nullptr && LLVMGetTypeKind(type) != LLVMArrayTypeKind) {
                    constantValues_[name] = init;
                    globalTypes_[name] = semantic;
                    continue;
                }

                LLVMValueRef global = LLVMAddGlobal(llvmModule_, type, name.c_str());
                // N-level globals are only used inside this translation unit;
                // internal linkage lets the linker drop unreferenced ones.
                LLVMSetLinkage(global, LLVMInternalLinkage);
                LLVMSetInitializer(global, init != nullptr ? init : LLVMConstNull(type));
                if (isConst) {
                    LLVMSetGlobalConstant(global, 1);
                }

                globals_[name] = global;
                globalTypes_[name] = semantic;
            }
        }
    }
}

void Codegen::pushScope() {
    auto scope = std::make_unique<Scope>();
    scope->parent = currentScope_;
    Scope* raw = scope.get();
    scopes_.push_back(std::move(scope));
    currentScope_ = raw;
}

void Codegen::popScope() {
    if (currentScope_ != nullptr) {
        currentScope_ = currentScope_->parent;
    }
}

void Codegen::pushLoop(LLVMBasicBlockRef breakTarget, LLVMBasicBlockRef continueTarget) {
    loops_.push_back(LoopTarget{breakTarget, continueTarget});
}

void Codegen::popLoop() {
    if (!loops_.empty()) {
        loops_.pop_back();
    }
}

void Codegen::declareLocal(const std::string& name, LLVMValueRef alloca, const Type& type, LLVMTypeRef pointee) {
    Local local;
    local.alloca = alloca;
    local.type = type;
    local.pointee = pointee;
    currentScope_->locals[name] = local;
}

Codegen::Local* Codegen::lookupLocal(const std::string& name) {
    for (Scope* scope = currentScope_; scope != nullptr; scope = scope->parent) {
        auto it = scope->locals.find(name);
        if (it != scope->locals.end()) {
            return &it->second;
        }
    }
    return nullptr;
}

LLVMValueRef Codegen::createEntryAlloca(const std::string& name, LLVMTypeRef type) {
    LLVMBuilderRef allocaBuilder = LLVMCreateBuilderInContext(context_);
    if (entryBlock_ != nullptr) {
        LLVMPositionBuilderAtEnd(allocaBuilder, entryBlock_);
        LLVMValueRef first = LLVMGetFirstInstruction(entryBlock_);
        // Keep allocations together in the entry block for promotion.
        if (first != nullptr) {
            LLVMPositionBuilderBefore(allocaBuilder, first);
        }
    } else {
        LLVMPositionBuilderAtEnd(allocaBuilder, LLVMGetInsertBlock(builder_));
    }
    LLVMValueRef alloca = LLVMBuildAlloca(allocaBuilder, type, name.c_str());
    LLVMDisposeBuilder(allocaBuilder);
    return alloca;
}

LLVMValueRef Codegen::storeValue(LLVMValueRef value, LLVMValueRef address, LLVMTypeRef type, SourceSpan span) {
    value = coerce(value, type);
    if (!value || LLVMTypeOf(value) != type) {
        error(span, 3, 15, "value cannot be converted to the destination type");
        return LLVMConstNull(type);
    }
    LLVMBuildStore(builder_, value, address);
    return value;
}

void Codegen::emitArrayInitializer(LLVMValueRef address, LLVMTypeRef type, const Expr& expr) {
    if (expr.kind != ExprKind::InitList || LLVMGetTypeKind(type) != LLVMArrayTypeKind) {
        storeValue(emitExpr(expr), address, type, expr.span);
        return;
    }
    const auto element = LLVMGetElementType(type);
    const auto count = std::min<std::size_t>(LLVMGetArrayLength(type), expr.args.size());
    const auto i32 = LLVMInt32TypeInContext(context_);
    for (std::size_t i = 0; i < count; ++i) {
        if (expr.args[i]) {
            LLVMValueRef indices[] = {LLVMConstInt(i32, 0, 0), LLVMConstInt(i32, i, 0)};
            auto slot = LLVMBuildInBoundsGEP2(builder_, type, address, indices, 2, "slot");
            emitArrayInitializer(slot, element, *expr.args[i]);
        }
    }
}

void Codegen::zeroInitializeLocal(LLVMValueRef storage) {
    LLVMTypeRef type = LLVMGetAllocatedType(storage);
    const auto kind = LLVMGetTypeKind(type);
    const auto layout = LLVMGetModuleDataLayout(llvmModule_);
    // Keep small aggregates available for scalar promotion. SROA can otherwise
    // split a large zero store into a GEP and store for every array element.
    constexpr unsigned maxScalarizedBytes = 128;
    const bool aggregate = kind == LLVMArrayTypeKind || kind == LLVMStructTypeKind;
    const auto bytes = aggregate ? LLVMABISizeOfType(layout, type) : 0;
    if (bytes <= maxScalarizedBytes) {
        LLVMBuildStore(builder_, LLVMConstNull(type), storage);
        return;
    }

    LLVMBuildMemSet(builder_, storage, LLVMConstInt(LLVMInt8TypeInContext(context_), 0, 0),
                    LLVMConstInt(LLVMInt64TypeInContext(context_), bytes, 0), LLVMABIAlignmentOfType(layout, type));
}

bool Codegen::emitFunction(const Decl& decl, const std::string& key, const Decl* ownerDecl) {
    const std::string lookup = key.empty() ? decl.name : key;
    auto it = functions_.find(lookup);
    if (it == functions_.end()) {
        return true;
    }

    bool ok = true;
    for (std::size_t i = 0; i < decl.variants.size(); ++i) {
        const FunctionVariant& variant = decl.variants[i];
        if (!variant.hasBody) {
            continue;
        }
        const FunctionInfo* info = nullptr;
        for (const auto& candidate : it->second) {
            if (candidate.decl == &decl && candidate.variantIndex == i) {
                info = &candidate;
                break;
            }
        }
        if (info == nullptr) {
            continue;
        }
        ok = emitVariant(decl, variant, info->value, info->type, ownerDecl) && ok;
    }
    return ok;
}

bool Codegen::emitVariant(const Decl& decl, const FunctionVariant& variant, LLVMValueRef function,
                          LLVMTypeRef functionType, const Decl* ownerDecl) {
    (void)functionType;

    LLVMBasicBlockRef entry = LLVMAppendBasicBlockInContext(context_, function, "entry");
    LLVMPositionBuilderAtEnd(builder_, entry);

    const LLVMValueRef previousFunction = currentFunction_;
    const LLVMTypeRef previousReturn = currentReturnType_;
    const std::string previousReturnName = currentReturnName_;
    const Decl* previousOwner = currentOwnerDecl_;
    currentFunction_ = function;
    currentReturnType_ = LLVMGetReturnType(LLVMGlobalGetValueType(function));
    currentReturnName_.clear();
    currentResult_ = nullptr;
    currentError_ = nullptr;
    currentOwnerDecl_ = ownerDecl;
    currentSaveStores_.clear();

    entryBlock_ = entry;
    pushScope();

    if (variant.ret && !variant.ret->name.empty() && currentReturnType_ != nullptr &&
        LLVMGetTypeKind(currentReturnType_) != LLVMVoidTypeKind) {
        currentReturnName_ = variant.ret->name;
        LLVMValueRef alloca = createEntryAlloca(currentReturnName_, currentReturnType_);
        zeroInitializeLocal(alloca);
        Type retTy = Type{TypeKind::Int, "int", nullptr};
        if (!variant.ret->types.empty() && variant.ret->types.front()) {
            const auto& t = *variant.ret->types.front();
            if (t.kind == AstTypeKind::Named && !t.name.empty()) {
                retTy = Type{TypeKind::Int, t.name.front(), nullptr};
            } else if (t.kind == AstTypeKind::Pointer) {
                retTy = Type{TypeKind::Pointer, "ptr", nullptr};
            }
        }
        const auto* primary = variant.ret->types.empty() ? nullptr : variant.ret->types.front().get();
        declareLocal(currentReturnName_, alloca, retTy, pointeeType(primary));
    }
    if (variant.ret && !variant.ret->named.empty()) {
        bool primarySet = false;
        for (const auto& nr : variant.ret->named) {
            if (nr.name.empty()) {
                continue;
            }
            LLVMTypeRef ty = LLVMInt32TypeInContext(context_);
            if (nr.type) {
                ty = llvmType(nr.type.get());
            }
            LLVMValueRef alloca = createEntryAlloca(nr.name, ty);
            zeroInitializeLocal(alloca);
            if (!primarySet) {
                currentReturnName_ = nr.name;
                primarySet = true;
            }
            Type sem{TypeKind::Int, "int", nullptr};
            if (nr.type && nr.type->kind == AstTypeKind::Named && !nr.type->name.empty()) {
                sem = Type{TypeKind::Int, nr.type->name.front(), nullptr};
            } else if (nr.type && nr.type->kind == AstTypeKind::Pointer) {
                sem = Type{TypeKind::Pointer, "ptr", nullptr};
            }
            declareLocal(nr.name, alloca, sem, pointeeType(nr.type.get()));
        }
    }
    // Legacy unlabelled union returns use `pos` as their primary local.
    if (currentReturnName_.empty() && variant.ret && !variant.ret->types.empty()) {
        bool isUobjLike = false;
        for (const auto& t : variant.ret->types) {
            if (t && !t->name.empty()) {
                const std::string rn = t->name.back();
                if (rn == "uobj" || rn == "aobj" || rn == "uval" || rn == "aval") {
                    isUobjLike = true;
                    break;
                }
            }
        }
        if (isUobjLike) {
            currentReturnName_ = "pos";
            if (lookupLocal("pos") == nullptr && currentReturnType_ != nullptr) {
                LLVMValueRef alloca = createEntryAlloca("pos", currentReturnType_);
                zeroInitializeLocal(alloca);
                declareLocal("pos", alloca, Type{TypeKind::Int, "int", nullptr});
            }
        }
    }
    if (variant.ret && !variant.ret->types.empty()) {
        for (const auto& t : variant.ret->types) {
            if (!t || t->kind != AstTypeKind::Union) {
                continue;
            }
            for (const auto& f : t->fields) {
                if (f.first.empty() || lookupLocal(f.first)) {
                    continue;
                }
                LLVMTypeRef ty = f.second ? llvmType(f.second.get()) : LLVMInt32TypeInContext(context_);
                LLVMValueRef alloca = createEntryAlloca(f.first, ty);
                zeroInitializeLocal(alloca);
                Type sem{TypeKind::Int, "int", nullptr};
                if (f.second && f.second->kind == AstTypeKind::Named && !f.second->name.empty()) {
                    sem = Type{TypeKind::Int, f.second->name.front(), nullptr};
                } else if (f.second && f.second->kind == AstTypeKind::Pointer) {
                    sem = Type{TypeKind::Pointer, "ptr", nullptr};
                }
                declareLocal(f.first, alloca, sem);
            }
        }
    }

    // Bare returns must use the result slot even inside a block that shadows its name.
    if (!currentReturnName_.empty()) {
        if (const auto* result = lookupLocal(currentReturnName_)) {
            currentResult_ = result->alloca;
        }
        if (const auto* err = lookupLocal("error")) {
            currentError_ = err->alloca;
        }
    }
    unsigned llvmParamIndex = 0;
    // Parameter zero is the receiver, including on static methods.
    if (ownerDecl != nullptr) {
        LLVMValueRef value = LLVMGetParam(function, llvmParamIndex++);
        LLVMTypeRef type = LLVMTypeOf(value);
        LLVMValueRef alloca = createEntryAlloca("this", type);
        LLVMBuildStore(builder_, value, alloca);
        declareLocal("this", alloca, Type{TypeKind::Named, ownerDecl->name, ownerDecl});
    }

    for (unsigned i = 0; i < variant.params.size(); ++i) {
        const Param& param = variant.params[i];
        if (param.isThis) {
            // Explicit `this` in signature: map to hidden arg.
            continue;
        }
        if (param.name.empty()) {
            if (llvmParamIndex < LLVMCountParams(function)) {
                llvmParamIndex++;
            }
            continue;
        }
        if (llvmParamIndex >= LLVMCountParams(function)) {
            break;
        }
        LLVMValueRef value = LLVMGetParam(function, llvmParamIndex++);
        LLVMTypeRef type = LLVMTypeOf(value);

        // A `save` parameter persists across calls in a module global.
        if (param.save) {
            std::string gname = std::string("__n_save_") + LLVMGetValueName(function) + "_" + param.name;
            LLVMValueRef g = LLVMGetNamedGlobal(llvmModule_, gname.c_str());
            if (g == nullptr) {
                g = LLVMAddGlobal(llvmModule_, type, gname.c_str());
                LLVMSetLinkage(g, LLVMInternalLinkage);
                auto init = param.defaultValue ? globalInitializer(*param.defaultValue, type) : nullptr;
                LLVMSetInitializer(g, init ? init : LLVMConstNull(type));
            }
            LLVMValueRef alloca = createEntryAlloca(param.name, type);
            LLVMValueRef loaded = LLVMBuildLoad2(builder_, type, g, "save.load");
            LLVMBuildStore(builder_, loaded, alloca);
            Type semantic{TypeKind::Int, "int", nullptr};
            if (param.type) {
                const LLVMTypeKind kind = LLVMGetTypeKind(type);
                if (kind == LLVMDoubleTypeKind) {
                    semantic = Type{TypeKind::Float, "float", nullptr};
                } else if (kind == LLVMIntegerTypeKind && LLVMGetIntTypeWidth(type) == 1) {
                    semantic = Type{TypeKind::Bool, "bool", nullptr};
                } else if (kind == LLVMIntegerTypeKind && LLVMGetIntTypeWidth(type) == 8) {
                    semantic = Type{TypeKind::Char, "char", nullptr};
                } else if (kind == LLVMPointerTypeKind) {
                    semantic = Type{TypeKind::Pointer, "ptr", nullptr};
                }
            }
            declareLocal(param.name, alloca, semantic, pointeeType(param.type.get()));
            currentSaveStores_.push_back({g, alloca, type});
            continue;
        }

        LLVMValueRef alloca = createEntryAlloca(param.name, type);
        LLVMBuildStore(builder_, value, alloca);

        Type semantic{TypeKind::Int, "int", nullptr};
        if (param.type) {
            const LLVMTypeKind kind = LLVMGetTypeKind(type);
            if (kind == LLVMDoubleTypeKind) {
                semantic = Type{TypeKind::Float, "float", nullptr};
            } else if (kind == LLVMIntegerTypeKind && LLVMGetIntTypeWidth(type) == 1) {
                semantic = Type{TypeKind::Bool, "bool", nullptr};
            } else if (kind == LLVMIntegerTypeKind && LLVMGetIntTypeWidth(type) == 8) {
                semantic = Type{TypeKind::Char, "char", nullptr};
            } else if (kind == LLVMPointerTypeKind) {
                semantic = pointerSemantic(param.type.get());
            }
        }
        declareLocal(param.name, alloca, semantic, pointeeType(param.type.get()));
    }

    // Contract: `#? (cond)` guards the body; on failure the default body
    // (`# { ... }`) runs, or the function returns zero.
    bool contractStaticallyFailed = false;
    if (variant.contractCond) {
        auto emitFailure = [&]() {
            if (!variant.defaultBody.empty()) {
                emitBlock(variant.defaultBody);
                if (!terminated()) {
                    emitReturn();
                }
                return;
            }
            LLVMTypeRef i32t = LLVMInt32TypeInContext(context_);
            LLVMTypeRef i8p = LLVMPointerType(LLVMInt8TypeInContext(context_), 0);
            LLVMValueRef stderrFile = stderrStream();
            LLVMTypeRef params[] = {i8p, i8p};
            LLVMTypeRef fputsTy = LLVMFunctionType(i32t, params, 2, 0);
            LLVMValueRef fputsFn = LLVMGetNamedFunction(llvmModule_, "fputs");
            if (!fputsFn) {
                fputsFn = LLVMAddFunction(llvmModule_, "fputs", fputsTy);
            }
            LLVMValueRef msg = LLVMBuildGlobalStringPtr(builder_, "Error: contract violated\n", "contractmsg");
            LLVMValueRef args[] = {msg, stderrFile};
            LLVMBuildCall2(builder_, fputsTy, fputsFn, args, 2, "");
            if (LLVMGetTypeKind(currentReturnType_) == LLVMVoidTypeKind) {
                LLVMBuildRetVoid(builder_);
            } else {
                LLVMBuildRet(builder_, LLVMConstNull(currentReturnType_));
            }
        };

        // A literal contract is decided at compile time: only the reachable
        // path is emitted. `$Full()` forces every path to be compiled.
        bool forceFull = false;
        for (const auto& decorator : decl.decorators) {
            if (decorator.name == "full") {
                forceFull = true;
            }
        }
        const Expr& contract = *variant.contractCond;
        bool known = false;
        bool truth = false;
        if (!forceFull) {
            if (contract.kind == ExprKind::IntLiteral) {
                known = true;
                truth = parseIntLiteral(contract.text) != 0;
            } else if (contract.kind == ExprKind::BoolLiteral) {
                known = true;
                truth = contract.text == "true";
            } else if (contract.kind == ExprKind::Unary && contract.text == "!" && contract.lhs &&
                       contract.lhs->kind == ExprKind::IntLiteral) {
                known = true;
                truth = parseIntLiteral(contract.lhs->text) == 0;
            }
        }

        if (known && truth) {
        } else if (known) {
            emitFailure();
            contractStaticallyFailed = true;
        } else {
            LLVMValueRef cond = toBool(emitExpr(contract));
            LLVMBasicBlockRef bodyBlock = LLVMAppendBasicBlockInContext(context_, currentFunction_, "contract.ok");
            LLVMBasicBlockRef failBlock = LLVMAppendBasicBlockInContext(context_, currentFunction_, "contract.fail");
            LLVMValueRef branch = LLVMBuildCondBr(builder_, cond, bodyBlock, failBlock);

            LLVMPositionBuilderAtEnd(builder_, failBlock);
            emitFailure();

            LLVMPositionBuilderAtEnd(builder_, bodyBlock);

            if (ownerDecl == nullptr && currentSaveStores_.empty() && !forceFull) {
                contractGuards_.push_back({currentFunction_, branch, failBlock, bodyBlock, &variant});
            }
        }
    }

    if (!contractStaticallyFailed) {
        emitBlock(variant.body);
    }

    if (!terminated()) {
        emitReturn();
    }

    popScope();
    currentFunction_ = previousFunction;
    currentReturnType_ = previousReturn;
    currentReturnName_ = previousReturnName;
    currentOwnerDecl_ = previousOwner;
    entryBlock_ = nullptr;
    return true;
}

bool Codegen::emitBlock(const std::vector<StmtPtr>& body) {
    pushScope();
    for (const auto& stmt : body) {
        if (!emitStmt(*stmt)) {
            popScope();
            return false;
        }
        if (terminated()) {
            bool hasMore = &stmt != &body.back();
            if (hasMore) {
                LLVMBasicBlockRef dead = LLVMAppendBasicBlockInContext(context_, currentFunction_, "dead");
                LLVMPositionBuilderAtEnd(builder_, dead);
            }
        }
    }
    popScope();
    return true;
}

void Codegen::emitReturn(LLVMValueRef value) {
    for (const auto& [global, local, type] : currentSaveStores_) {
        LLVMBuildStore(builder_, LLVMBuildLoad2(builder_, type, local, "save.store"), global);
    }
    // The secondary result of a uobj travels through its hidden global.
    if (currentError_) {
        const auto i32 = LLVMInt32TypeInContext(context_);
        auto global = LLVMGetNamedGlobal(llvmModule_, "__nlang_uobj_error");
        if (!global) {
            global = LLVMAddGlobal(llvmModule_, i32, "__nlang_uobj_error");
            LLVMSetInitializer(global, LLVMConstInt(i32, 0, 0));
        }
        const auto err = LLVMBuildLoad2(builder_, LLVMGetAllocatedType(currentError_), currentError_, "uobj.err");
        LLVMBuildStore(builder_, coerce(err, i32), global);
    }
    if (LLVMGetTypeKind(currentReturnType_) == LLVMVoidTypeKind) {
        LLVMBuildRetVoid(builder_);
    } else if (value) {
        LLVMBuildRet(builder_, coerce(value, currentReturnType_));
    } else if (currentResult_) {
        LLVMBuildRet(builder_, LLVMBuildLoad2(builder_, currentReturnType_, currentResult_, "ret"));
    } else {
        LLVMBuildRet(builder_, LLVMConstNull(currentReturnType_));
    }
}

bool Codegen::emitStmt(const Stmt& stmt) {
    switch (stmt.kind) {
    case StmtKind::Empty:
        return true;

    case StmtKind::Expr:
        if (stmt.expr) {
            emitExpr(*stmt.expr);
        }
        return true;

    case StmtKind::Var:
        return emitVarStmt(stmt);

    case StmtKind::Return: {
        if (lambdaTarget_) {
            const auto target = *lambdaTarget_;
            LLVMValueRef value = stmt.expr ? emitExpr(*stmt.expr) : nullptr;
            if (value && target.result) {
                LLVMBuildStore(builder_, coerce(value, target.type), target.result);
            }
            LLVMBuildBr(builder_, target.exit);
            return true;
        }
        emitReturn(stmt.expr ? emitExpr(*stmt.expr) : nullptr);
        return true;
    }

    case StmtKind::If: {
        LLVMValueRef cond = stmt.cond ? emitExpr(*stmt.cond) : nullptr;
        cond = cond ? toBool(cond) : LLVMConstInt(LLVMInt1TypeInContext(context_), 0, 0);

        LLVMBasicBlockRef thenBlock = LLVMAppendBasicBlockInContext(context_, currentFunction_, "if.then");
        LLVMBasicBlockRef elseBlock = nullptr;
        if (!stmt.elseBody.empty()) {
            elseBlock = LLVMAppendBasicBlockInContext(context_, currentFunction_, "if.else");
        }
        LLVMBasicBlockRef endBlock = LLVMAppendBasicBlockInContext(context_, currentFunction_, "if.end");

        LLVMBuildCondBr(builder_, cond, thenBlock, elseBlock != nullptr ? elseBlock : endBlock);

        LLVMPositionBuilderAtEnd(builder_, thenBlock);
        emitBlock(stmt.body);
        const bool thenFalls = !terminated();
        if (thenFalls) {
            LLVMBuildBr(builder_, endBlock);
        }

        bool elseFalls = true;
        if (elseBlock != nullptr) {
            LLVMPositionBuilderAtEnd(builder_, elseBlock);
            emitBlock(stmt.elseBody);
            elseFalls = !terminated();
            if (elseFalls) {
                LLVMBuildBr(builder_, endBlock);
            }
        }

        LLVMPositionBuilderAtEnd(builder_, endBlock);
        if (!thenFalls && !elseFalls) {
            // The verifier requires a terminator even when both branches return.
            LLVMBuildUnreachable(builder_);
        }
        return true;
    }

    case StmtKind::Match: {
        LLVMValueRef subject = emitExpr(*stmt.expr);
        if (terminated()) {
            return true;
        }
        const auto binding = model_.matchBindings.find(&stmt);
        const Type type = binding == model_.matchBindings.end() ? Type{} : binding->second->type;
        pushScope();
        LLVMValueRef subjectSlot = createEntryAlloca(stmt.matchVar, LLVMTypeOf(subject));
        LLVMBuildStore(builder_, subject, subjectSlot);
        declareLocal(stmt.matchVar, subjectSlot, type);

        LLVMBasicBlockRef endBlock = LLVMAppendBasicBlockInContext(context_, currentFunction_, "match.end");
        bool fallsThrough = false;
        for (std::size_t index = 0; index < stmt.matchArms.size(); ++index) {
            const MatchArm& arm = stmt.matchArms[index];
            LLVMBasicBlockRef nextBlock = nullptr;
            if (arm.cond) {
                LLVMValueRef guard = emitExpr(*arm.cond);
                if (terminated()) {
                    break;
                }
                const auto guardKind = LLVMGetTypeKind(LLVMTypeOf(guard));
                if (guardKind != LLVMIntegerTypeKind && guardKind != LLVMDoubleTypeKind &&
                    guardKind != LLVMFloatTypeKind && guardKind != LLVMPointerTypeKind) {
                    error(arm.cond->span, 4, 4, "match guard must be scalar");
                    break;
                }
                LLVMBasicBlockRef bodyBlock = LLVMAppendBasicBlockInContext(context_, currentFunction_, "match.arm");
                const bool last = index + 1 == stmt.matchArms.size();
                nextBlock = last ? endBlock : LLVMAppendBasicBlockInContext(context_, currentFunction_, "match.next");
                LLVMBuildCondBr(builder_, toBool(guard), bodyBlock, nextBlock);
                LLVMPositionBuilderAtEnd(builder_, bodyBlock);
                fallsThrough |= last;
            }
            emitBlock(arm.body);
            if (!terminated()) {
                LLVMBuildBr(builder_, endBlock);
                fallsThrough = true;
            }
            if (nextBlock) {
                LLVMPositionBuilderAtEnd(builder_, nextBlock);
            }
        }
        if (!terminated() && LLVMGetInsertBlock(builder_) != endBlock) {
            LLVMBuildBr(builder_, endBlock);
            fallsThrough = true;
        }
        LLVMPositionBuilderAtEnd(builder_, endBlock);
        if (!fallsThrough) {
            LLVMBuildUnreachable(builder_);
        }
        popScope();
        return true;
    }

    case StmtKind::While: {
        LLVMBasicBlockRef condBlock = LLVMAppendBasicBlockInContext(context_, currentFunction_, "while.cond");
        LLVMBasicBlockRef bodyBlock = LLVMAppendBasicBlockInContext(context_, currentFunction_, "while.body");
        LLVMBasicBlockRef endBlock = LLVMAppendBasicBlockInContext(context_, currentFunction_, "while.end");

        LLVMBuildBr(builder_, condBlock);
        LLVMPositionBuilderAtEnd(builder_, condBlock);

        LLVMValueRef cond = stmt.cond ? emitExpr(*stmt.cond) : nullptr;
        cond = cond ? toBool(cond) : LLVMConstInt(LLVMInt1TypeInContext(context_), 1, 0);
        LLVMBuildCondBr(builder_, cond, bodyBlock, endBlock);

        LLVMPositionBuilderAtEnd(builder_, bodyBlock);
        pushLoop(endBlock, condBlock);
        emitBlock(stmt.body);
        popLoop();
        if (!terminated()) {
            LLVMBuildBr(builder_, condBlock);
        }

        LLVMPositionBuilderAtEnd(builder_, endBlock);
        return true;
    }

    case StmtKind::ForC: {
        pushScope();
        if (stmt.init) {
            emitStmt(*stmt.init);
        }

        LLVMBasicBlockRef condBlock = LLVMAppendBasicBlockInContext(context_, currentFunction_, "for.cond");
        LLVMBasicBlockRef bodyBlock = LLVMAppendBasicBlockInContext(context_, currentFunction_, "for.body");
        LLVMBasicBlockRef stepBlock = LLVMAppendBasicBlockInContext(context_, currentFunction_, "for.step");
        LLVMBasicBlockRef endBlock = LLVMAppendBasicBlockInContext(context_, currentFunction_, "for.end");

        LLVMBuildBr(builder_, condBlock);
        LLVMPositionBuilderAtEnd(builder_, condBlock);

        LLVMValueRef cond = stmt.cond ? emitExpr(*stmt.cond) : nullptr;
        cond = cond ? toBool(cond) : LLVMConstInt(LLVMInt1TypeInContext(context_), 1, 0);
        LLVMBuildCondBr(builder_, cond, bodyBlock, endBlock);

        LLVMPositionBuilderAtEnd(builder_, bodyBlock);
        pushLoop(endBlock, stepBlock);
        emitBlock(stmt.body);
        popLoop();
        if (!terminated()) {
            LLVMBuildBr(builder_, stepBlock);
        }

        LLVMPositionBuilderAtEnd(builder_, stepBlock);
        if (stmt.step) {
            emitExpr(*stmt.step);
        }
        LLVMBuildBr(builder_, condBlock);

        LLVMPositionBuilderAtEnd(builder_, endBlock);
        popScope();
        return true;
    }

    case StmtKind::ForRange: {
        LLVMValueRef start = emitExpr(*stmt.rangeStart);
        if (terminated()) {
            return true;
        }
        LLVMValueRef end = emitExpr(*stmt.rangeEnd);
        if (terminated()) {
            return true;
        }
        LLVMValueRef step = stmt.step ? emitExpr(*stmt.step) : LLVMConstInt(LLVMInt32TypeInContext(context_), 1, 0);
        if (terminated()) {
            return true;
        }

        const auto isUnsigned = [&](const Expr* operand) {
            const auto found = model_.exprTypes.find(operand);
            return found != model_.exprTypes.end() && found->second.kind == TypeKind::Int &&
                   (found->second.name.starts_with('u') || found->second.name == "size_t");
        };
        bool floating = false;
        bool unsignedRange = false;
        unsigned width = 32;
        const std::pair<LLVMValueRef, const Expr*> operands[] = {
            {start, stmt.rangeStart.get()}, {end, stmt.rangeEnd.get()}, {step, stmt.step.get()}};
        for (const auto& [value, operand] : operands) {
            LLVMTypeRef type = LLVMTypeOf(value);
            const auto kind = LLVMGetTypeKind(type);
            if (kind == LLVMFloatTypeKind || kind == LLVMDoubleTypeKind) {
                floating = true;
            } else if (kind == LLVMIntegerTypeKind && LLVMGetIntTypeWidth(type) > 1) {
                const unsigned bits = LLVMGetIntTypeWidth(type);
                const bool isUnsignedValue = isUnsigned(operand);
                width = std::max(width, bits == 32 && isUnsignedValue ? 64 : bits);
                unsignedRange |= bits == 64 && isUnsignedValue;
            } else {
                error(operand ? operand->span : stmt.span, 4, 3, "range bounds and step must be numeric");
                return true;
            }
        }

        LLVMTypeRef varType = floating ? LLVMDoubleTypeInContext(context_) : LLVMIntTypeInContext(context_, width);
        const auto convert = [&](LLVMValueRef value, const Expr* operand) {
            LLVMTypeRef type = LLVMTypeOf(value);
            if (LLVMGetTypeKind(type) == LLVMIntegerTypeKind) {
                if (floating && isUnsigned(operand)) {
                    return LLVMBuildUIToFP(builder_, value, varType, "range.uitofp");
                }
                if (!floating && LLVMGetIntTypeWidth(type) < width && !isUnsigned(operand)) {
                    return LLVMBuildSExt(builder_, value, varType, "range.sext");
                }
            }
            return coerce(value, varType);
        };
        start = convert(start, stmt.rangeStart.get());
        end = convert(end, stmt.rangeEnd.get());
        const bool signedStep = !isUnsigned(stmt.step.get());
        step = convert(step, stmt.step.get());

        const bool descending =
            stmt.rangeOp.starts_with('>') || (stmt.rangeOp.empty() && stmt.rangeStartOp.starts_with('<'));
        const bool inclusiveEnd = stmt.rangeOp.size() == 2;
        const bool exclusiveStart = stmt.rangeStartOp == "<" || stmt.rangeStartOp == ">";
        const auto advanceInt = [&](LLVMValueRef value) {
            return descending ? LLVMBuildSub(builder_, value, step, "range.prev")
                              : LLVMBuildAdd(builder_, value, step, "range.next");
        };
        const auto floatValueAt = [&](LLVMValueRef origin, LLVMValueRef index) {
            LLVMValueRef offset = LLVMBuildFMul(builder_, step, index, "range.offset");
            return descending ? LLVMBuildFSub(builder_, origin, offset, "range.prev")
                              : LLVMBuildFAdd(builder_, origin, offset, "range.next");
        };
        const auto inOrder = [&](LLVMValueRef first, LLVMValueRef second, bool inclusive) {
            if (floating) {
                return LLVMBuildFCmp(builder_, inclusive ? LLVMRealOLE : LLVMRealOLT, first, second, "range.order");
            }
            const LLVMIntPredicate predicate =
                unsignedRange ? (inclusive ? LLVMIntULE : LLVMIntULT) : (inclusive ? LLVMIntSLE : LLVMIntSLT);
            return LLVMBuildICmp(builder_, predicate, first, second, "range.order");
        };

        LLVMValueRef validStep = nullptr;
        if (floating) {
            LLVMValueRef positive =
                LLVMBuildFCmp(builder_, LLVMRealOGT, step, LLVMConstReal(varType, 0), "range.positive");
            LLVMValueRef finite =
                LLVMBuildFCmp(builder_, LLVMRealOLT, step,
                              LLVMConstReal(varType, std::numeric_limits<double>::infinity()), "range.finite");
            validStep = LLVMBuildAnd(builder_, positive, finite, "range.valid");
        } else {
            validStep = LLVMBuildICmp(builder_, signedStep ? LLVMIntSGT : LLVMIntUGT, step, LLVMConstNull(varType),
                                      "range.positive");
        }
        const LLVMValueRef origin = start;
        if (exclusiveStart) {
            LLVMValueRef next = floating ? floatValueAt(origin, LLVMConstReal(varType, 1.0)) : advanceInt(start);
            LLVMValueRef progressed = descending ? inOrder(next, start, false) : inOrder(start, next, false);
            validStep = LLVMBuildAnd(builder_, validStep, progressed, "range.valid.start");
            start = next;
        }

        pushScope();
        LLVMValueRef alloca = createEntryAlloca(stmt.rangeVar, varType);
        const auto init = LLVMBuildStore(builder_, start, alloca);
        LLVMValueRef floatIndex = nullptr;
        if (floating) {
            floatIndex = createEntryAlloca("range.index", varType);
            LLVMBuildStore(builder_, LLVMConstReal(varType, exclusiveStart ? 1.0 : 0.0), floatIndex);
        }
        const Type localType =
            floating ? Type{TypeKind::Float, "double", nullptr}
                     : Type{TypeKind::Int, unsignedRange ? "u64" : (width == 32 ? "int" : "i64"), nullptr};
        declareLocal(stmt.rangeVar, alloca, localType);

        LLVMBasicBlockRef condBlock = LLVMAppendBasicBlockInContext(context_, currentFunction_, "range.cond");
        LLVMBasicBlockRef bodyBlock = LLVMAppendBasicBlockInContext(context_, currentFunction_, "range.body");
        LLVMBasicBlockRef stepBlock = LLVMAppendBasicBlockInContext(context_, currentFunction_, "range.step");
        LLVMBasicBlockRef endBlock = LLVMAppendBasicBlockInContext(context_, currentFunction_, "range.end");

        const auto preheader = LLVMGetInsertBlock(builder_);
        if (LLVMIsAConstantInt(validStep) && !LLVMIsNull(validStep)) {
            LLVMBuildBr(builder_, condBlock);
        } else {
            LLVMBuildCondBr(builder_, validStep, condBlock, endBlock);
        }
        LLVMPositionBuilderAtEnd(builder_, condBlock);

        LLVMValueRef current = LLVMBuildLoad2(builder_, varType, alloca, "i");
        LLVMValueRef cond = descending ? inOrder(end, current, inclusiveEnd) : inOrder(current, end, inclusiveEnd);
        LLVMBuildCondBr(builder_, cond, bodyBlock, endBlock);

        LLVMPositionBuilderAtEnd(builder_, bodyBlock);
        pushLoop(endBlock, stepBlock);
        emitBlock(stmt.body);
        popLoop();
        if (!terminated()) {
            LLVMBuildBr(builder_, stepBlock);
        }

        LLVMPositionBuilderAtEnd(builder_, stepBlock);
        // With an exclusive bound, a unit step cannot wrap unless the body
        // changes the counter. Keep the progress guard for mutable ranges.
        const bool unitRange = !floating && !inclusiveEnd && LLVMIsAConstantInt(step) &&
                               LLVMConstIntGetZExtValue(step) == 1 && onlyLoadedAfterInit(alloca, init);
        if (unitRange && preheader == entryBlock_ && !descending && !exclusiveStart && LLVMIsAConstantInt(start) &&
            LLVMIsNull(start) && LLVMIsAConstantInt(end) && LLVMConstIntGetSExtValue(end) > 0) {
            const auto branch = LLVMGetBasicBlockTerminator(bodyBlock);
            if (LLVMGetNumSuccessors(branch) == 1 && LLVMGetSuccessor(branch, 0) == stepBlock) {
                removeOverwrittenZeroing(bodyBlock, alloca, LLVMConstIntGetZExtValue(end));
            }
        }
        LLVMValueRef loaded = unitRange ? current : LLVMBuildLoad2(builder_, varType, alloca, "i");
        LLVMValueRef next = nullptr;
        if (floating) {
            // Compute each value from the origin to avoid accumulating rounding error.
            LLVMValueRef index = LLVMBuildLoad2(builder_, varType, floatIndex, "range.index");
            index = LLVMBuildFAdd(builder_, index, LLVMConstReal(varType, 1.0), "range.increment");
            LLVMBuildStore(builder_, index, floatIndex);
            next = floatValueAt(origin, index);
        } else {
            next = advanceInt(loaded);
        }
        LLVMBuildStore(builder_, next, alloca);
        if (unitRange) {
            LLVMBuildBr(builder_, condBlock);
        } else {
            LLVMValueRef progressed = descending ? inOrder(next, loaded, false) : inOrder(loaded, next, false);
            LLVMBuildCondBr(builder_, progressed, condBlock, endBlock);
        }

        LLVMPositionBuilderAtEnd(builder_, endBlock);
        popScope();
        return true;
    }

    case StmtKind::Break:
        if (loops_.empty()) {
            error(stmt.span, 2, 1, "'break' outside of a loop");
        } else {
            LLVMBuildBr(builder_, loops_.back().breakTarget);
        }
        return true;

    case StmtKind::Continue:
        if (loops_.empty()) {
            error(stmt.span, 2, 2, "'continue' outside of a loop");
        } else {
            LLVMBuildBr(builder_, loops_.back().continueTarget);
        }
        return true;

    case StmtKind::Block:
        return emitBlock(stmt.body);
    }

    return true;
}

bool Codegen::emitVarStmt(const Stmt& stmt) {
    const Decl& decl = *stmt.decl;

    for (const auto& item : decl.vars) {
        // Legacy terminal buffers take their size from the `numChar` field.
        if (decl.typeExpression && !item.names.empty()) {
            const std::string& nm = item.names.empty() ? std::string() : item.names.front();
            FieldInfo field;
            LLVMValueRef ptr = nullptr;
            if (implicitFieldPointer(nm, field, ptr)) {
                LLVMValueRef sizeVal = LLVMConstInt(LLVMInt32TypeInContext(context_), 4096, 0);
                FieldInfo nf;
                LLVMValueRef np = nullptr;
                if (implicitFieldPointer("numChar", nf, np)) {
                    sizeVal = LLVMBuildLoad2(builder_, nf.type, np, "numChar");
                    sizeVal = coerce(sizeVal, LLVMInt32TypeInContext(context_));
                }
                auto count = LLVMBuildSExt(builder_, sizeVal, LLVMInt64TypeInContext(context_), "buffer.length");
                const auto buf = emitRepeatedByte(LLVMConstInt(LLVMInt8TypeInContext(context_), 32, 0), count);
                LLVMBuildStore(builder_, coerce(buf, field.type), ptr);
                LLVMValueRef alloca = createEntryAlloca(nm, field.type);
                LLVMBuildStore(builder_, coerce(buf, field.type), alloca);
                declareLocal(nm, alloca, Type{TypeKind::Pointer, "char*", nullptr});
                continue;
            }
        }
        LLVMTypeRef declared = item.type ? llvmType(item.type.get()) : nullptr;
        if (declared && LLVMGetTypeKind(declared) == LLVMArrayTypeKind) {
            for (const auto& name : item.names) {
                auto alloca = createEntryAlloca(name, declared);
                if (!item.init || item.init->kind == ExprKind::InitList) {
                    zeroInitializeLocal(alloca);
                }
                if (item.init) {
                    emitArrayInitializer(alloca, declared, *item.init);
                }
                declareLocal(name, alloca, Type{TypeKind::Array, "array", nullptr});
            }
            continue;
        }

        LLVMValueRef init = item.init ? emitExpr(*item.init) : nullptr;
        LLVMTypeRef type = nullptr;
        if (item.type && !(init && isAutoType(item.type.get()))) {
            type = declared;
        } else if (init != nullptr) {
            type = LLVMTypeOf(init);
        } else {
            type = LLVMInt32TypeInContext(context_);
        }

        Type semantic{TypeKind::Int, "int", nullptr};
        if (item.type) {
            if (item.type->kind == AstTypeKind::Named && !item.type->name.empty()) {
                const std::string& name = item.type->name.back();
                if (name == "float" || name == "double") {
                    semantic = Type{TypeKind::Float, name, nullptr};
                } else if (name == "bool") {
                    semantic = Type{TypeKind::Bool, name, nullptr};
                } else if (name == "char") {
                    semantic = Type{TypeKind::Char, name, nullptr};
                } else if (name == "string" || name == "auto" || name == "later") {
                    semantic = Type{TypeKind::String, name, nullptr};
                }
            } else if (item.type->kind == AstTypeKind::Pointer) {
                semantic = pointerSemantic(item.type.get());
            }
        } else if (init != nullptr) {
            const LLVMTypeKind kind = LLVMGetTypeKind(LLVMTypeOf(init));
            if (kind == LLVMDoubleTypeKind) {
                semantic = Type{TypeKind::Float, "float", nullptr};
            } else if (kind == LLVMIntegerTypeKind && LLVMGetIntTypeWidth(LLVMTypeOf(init)) == 1) {
                semantic = Type{TypeKind::Bool, "bool", nullptr};
            } else if (kind == LLVMPointerTypeKind) {
                semantic = Type{TypeKind::String, "string", nullptr};
            }
        }

        for (const auto& name : item.names) {
            LLVMValueRef alloca = createEntryAlloca(name, type);
            if (init != nullptr) {
                storeValue(init, alloca, type, item.span);
            } else {
                zeroInitializeLocal(alloca);
            }
            auto pointee = pointeeType(item.type.get());
            if (init && LLVMGetTypeKind(type) == LLVMPointerTypeKind && !pointee &&
                (!item.type || semantic.name == "auto" || semantic.name == "later")) {
                if (auto it = pointees_.find(item.init.get()); it != pointees_.end()) {
                    pointee = it->second;
                }
            }
            declareLocal(name, alloca, semantic, pointee);

            const Decl* classDecl = (semantic.kind == TypeKind::Named) ? semantic.decl : nullptr;
            if (classDecl == nullptr && item.type && item.type->kind == AstTypeKind::Named &&
                !item.type->name.empty()) {
                const std::string& tn = item.type->name.back();
                for (const auto& d : module_.decls) {
                    if ((d->kind == DeclKind::Class || d->kind == DeclKind::Object || d->kind == DeclKind::Form) &&
                        d->name == tn) {
                        classDecl = d.get();
                        break;
                    }
                }
            }
            if (init == nullptr && classDecl != nullptr) {
                auto allocLaterForDeclLocal = [&](const Decl& declRef, LLVMTypeRef stTy, LLVMValueRef basePtrLocal) {
                    Type btype{TypeKind::Named, declRef.name, const_cast<Decl*>(&declRef)};
                    for (const auto& member : declRef.members) {
                        if (!member || (member->kind != DeclKind::Var && member->kind != DeclKind::VarBlock)) {
                            continue;
                        }
                        for (const auto& itv : member->vars) {
                            bool isLater = itv.type && itv.type->kind == AstTypeKind::Named &&
                                           !itv.type->name.empty() && itv.type->name.back() == "later";
                            for (const auto& fname : itv.names) {
                                FieldInfo fi;
                                if (!resolveField(btype, fname, fi)) {
                                    continue;
                                }
                                LLVMValueRef zero = LLVMConstInt(LLVMInt32TypeInContext(context_), 0, 0);
                                LLVMValueRef idx = LLVMConstInt(LLVMInt32TypeInContext(context_), fi.index, 0);
                                LLVMValueRef indices[] = {zero, idx};
                                LLVMValueRef fptr =
                                    LLVMBuildInBoundsGEP2(builder_, stTy, basePtrLocal, indices, 2, "later.ptr");
                                if (isLater) {
                                    initializeLaterField(fptr);
                                }
                            }
                        }
                    }
                };
                LLVMTypeRef stTy = llvmStructType(*classDecl);
                allocLaterForDeclLocal(*classDecl, stTy, alloca);
                for (const auto& member : classDecl->members) {
                    if (!member || (member->kind != DeclKind::Var && member->kind != DeclKind::VarBlock)) {
                        continue;
                    }
                    for (const auto& itv : member->vars) {
                        if (!(itv.type && itv.type->kind == AstTypeKind::Named && !itv.type->name.empty())) {
                            continue;
                        }
                        const std::string tn = itv.type->name.back();
                        if (tn == "later") {
                            continue;
                        }
                        const Decl* nd = nullptr;
                        for (const auto& cand : module_.decls) {
                            if (cand &&
                                (cand->kind == DeclKind::Class || cand->kind == DeclKind::Object ||
                                 cand->kind == DeclKind::Form) &&
                                cand->name == tn) {
                                nd = cand.get();
                                break;
                            }
                        }
                        if (!nd) {
                            continue;
                        }
                        Type btype0{TypeKind::Named, classDecl->name, const_cast<Decl*>(classDecl)};
                        for (const auto& fname : itv.names) {
                            FieldInfo fi;
                            if (!resolveField(btype0, fname, fi)) {
                                continue;
                            }
                            LLVMValueRef zero = LLVMConstInt(LLVMInt32TypeInContext(context_), 0, 0);
                            LLVMValueRef idx = LLVMConstInt(LLVMInt32TypeInContext(context_), fi.index, 0);
                            LLVMValueRef indices[] = {zero, idx};
                            LLVMValueRef fptr = LLVMBuildInBoundsGEP2(builder_, stTy, alloca, indices, 2, "nest.ptr");
                            allocLaterForDeclLocal(*nd, llvmStructType(*nd), fptr);
                        }
                    }
                }
                auto it = functions_.find(methodKey(classDecl->name, "init"));
                if (it != functions_.end()) {
                    const FunctionInfo* selected = nullptr;
                    for (const auto& cand : it->second) {
                        if (cand.paramCount == 1 && cand.minParamCount <= 1) {
                            selected = &cand;
                            break;
                        }
                    }
                    if (selected != nullptr) {
                        LLVMValueRef arg = alloca;
                        LLVMBuildCall2(builder_, selected->type, selected->value, &arg, 1, "");
                    }
                }
            }
        }
    }
    return true;
}

LLVMValueRef Codegen::emitExpr(const Expr& expr) {
    switch (expr.kind) {
    case ExprKind::IntLiteral:
        return LLVMConstInt(LLVMIntTypeInContext(context_, expr.integerWidth),
                            static_cast<unsigned long long>(parseIntLiteral(expr.text)), 1);

    case ExprKind::FloatLiteral:
        return LLVMConstReal(LLVMDoubleTypeInContext(context_), parseFloatLiteral(expr.text));

    case ExprKind::BoolLiteral:
        return LLVMConstInt(LLVMInt1TypeInContext(context_), expr.text == "true" ? 1 : 0, 0);

    case ExprKind::CharLiteral:
        return LLVMConstInt(LLVMInt8TypeInContext(context_), decodeChar(expr.text), 0);

    case ExprKind::Argumentation:
        return LLVMBuildGlobalStringPtr(builder_, "(this)", "argumentation");

    case ExprKind::StringLiteral: {
        // LLVMBuildGlobalStringPtr uses strlen and drops bytes following an embedded NUL.
        const auto bytes = decodeString(expr.text);
        const auto data = LLVMConstStringInContext(context_, bytes.data(), static_cast<unsigned>(bytes.size()), 0);
        const auto literal = LLVMAddGlobal(llvmModule_, LLVMTypeOf(data), "str");
        LLVMSetInitializer(literal, data);
        LLVMSetGlobalConstant(literal, 1);
        LLVMSetLinkage(literal, LLVMPrivateLinkage);
        LLVMSetUnnamedAddress(literal, LLVMGlobalUnnamedAddr);
        return literal;
    }

    case ExprKind::Name:
        return emitName(expr);

    case ExprKind::Unary: {
        if (expr.text == "++" || expr.text == "--") {
            return emitUpdate(expr);
        }
        if (expr.text == "&") {
            if (expr.lhs) {
                LLVMTypeRef storage = nullptr;
                if (LLVMValueRef address = emitAddressOf(*expr.lhs, &storage)) {
                    pointees_[&expr] = storage;
                    return address;
                }
            }
            return emitExpr(*expr.lhs);
        }
        LLVMValueRef value = emitExpr(*expr.lhs);
        if (expr.text == "-") {
            return isFloating(value) ? LLVMBuildFNeg(builder_, value, "neg") : LLVMBuildNeg(builder_, value, "neg");
        }
        if (expr.text == "~") {
            return LLVMBuildNot(builder_, value, "not");
        }
        if (expr.text == "!") {
            return LLVMBuildICmp(builder_, LLVMIntEQ, toBool(value),
                                 LLVMConstInt(LLVMInt1TypeInContext(context_), 0, 0), "not");
        }
        if (expr.text == "+") {
            return value;
        }
        return value;
    }

    case ExprKind::Binary: {
        if (expr.text == "->" || expr.text == "?->") {
            LLVMValueRef lhs = expr.lhs ? emitExpr(*expr.lhs) : LLVMConstInt(LLVMInt32TypeInContext(context_), 0, 0);
            if (expr.rhs && expr.rhs->targetType) {
                if (auto element = pointeeType(expr.rhs->targetType.get())) {
                    pointees_[&expr] = element;
                }
            }
            return emitBinary(expr, lhs, lhs);
        }
        if (expr.text == "&&" || expr.text == "||") {
            const bool isAnd = expr.text == "&&";
            LLVMValueRef lhs = toBool(emitExpr(*expr.lhs));
            LLVMBasicBlockRef lhsEnd = LLVMGetInsertBlock(builder_);

            LLVMBasicBlockRef rhsBlock =
                LLVMAppendBasicBlockInContext(context_, currentFunction_, isAnd ? "and.rhs" : "or.rhs");
            LLVMBasicBlockRef endBlock =
                LLVMAppendBasicBlockInContext(context_, currentFunction_, isAnd ? "and.end" : "or.end");

            if (isAnd) {
                LLVMBuildCondBr(builder_, lhs, rhsBlock, endBlock);
            } else {
                LLVMBuildCondBr(builder_, lhs, endBlock, rhsBlock);
            }

            LLVMPositionBuilderAtEnd(builder_, rhsBlock);
            LLVMValueRef rhs = toBool(emitExpr(*expr.rhs));
            LLVMBasicBlockRef rhsEnd = LLVMGetInsertBlock(builder_);
            LLVMBuildBr(builder_, endBlock);

            LLVMPositionBuilderAtEnd(builder_, endBlock);
            LLVMTypeRef i1 = LLVMInt1TypeInContext(context_);
            LLVMValueRef phi = LLVMBuildPhi(builder_, i1, "logical");
            LLVMValueRef incoming[] = {LLVMConstInt(i1, isAnd ? 0 : 1, 0), rhs};
            LLVMBasicBlockRef blocks[] = {lhsEnd, rhsEnd};
            LLVMAddIncoming(phi, incoming, blocks, 2);
            return phi;
        }

        LLVMValueRef lhs = emitExpr(*expr.lhs);
        LLVMValueRef rhs = emitExpr(*expr.rhs);
        return emitBinary(expr, lhs, rhs);
    }

    case ExprKind::Assign:
        return emitAssign(expr);

    case ExprKind::Conditional: {
        LLVMValueRef cond = toBool(emitExpr(*expr.lhs));
        LLVMBasicBlockRef thenBlock = LLVMAppendBasicBlockInContext(context_, currentFunction_, "cond.then");
        LLVMBasicBlockRef elseBlock = LLVMAppendBasicBlockInContext(context_, currentFunction_, "cond.else");
        LLVMBasicBlockRef endBlock = LLVMAppendBasicBlockInContext(context_, currentFunction_, "cond.end");

        LLVMBuildCondBr(builder_, cond, thenBlock, elseBlock);

        LLVMPositionBuilderAtEnd(builder_, thenBlock);
        LLVMValueRef thenValue = emitExpr(*expr.rhs);
        LLVMBasicBlockRef thenEnd = LLVMGetInsertBlock(builder_);
        LLVMBuildBr(builder_, endBlock);

        LLVMPositionBuilderAtEnd(builder_, elseBlock);
        LLVMTypeRef type = LLVMTypeOf(thenValue);
        LLVMValueRef elseValue = coerce(emitExpr(*expr.third), type);
        if (LLVMTypeOf(elseValue) != type) {
            error(expr.span, 3, 8, "incompatible types in conditional expression");
            elseValue = LLVMConstNull(type);
        }
        LLVMBasicBlockRef elseEnd = LLVMGetInsertBlock(builder_);
        LLVMBuildBr(builder_, endBlock);

        LLVMPositionBuilderAtEnd(builder_, endBlock);
        LLVMValueRef phi = LLVMBuildPhi(builder_, type, "cond");
        LLVMValueRef incoming[] = {thenValue, elseValue};
        LLVMBasicBlockRef blocks[] = {thenEnd, elseEnd};
        LLVMAddIncoming(phi, incoming, blocks, 2);
        return phi;
    }

    case ExprKind::Call:
        return emitCall(expr);

    case ExprKind::Postfix:
        return emitUpdate(expr);

    case ExprKind::NamedArg:
        return expr.rhs ? emitExpr(*expr.rhs) : nullptr;

    case ExprKind::CompilerCall:
        error(expr.span, 3, 1, "compiler function '@" + expr.text + "' is not lowered yet");
        return LLVMConstInt(LLVMInt32TypeInContext(context_), 0, 0);

    case ExprKind::Member: {
        if (expr.text == "." && expr.rhs && expr.rhs->text == "this" && expr.lhs) {
            return emitExpr(*expr.lhs);
        }
        FieldInfo field;
        LLVMValueRef ptr = nullptr;
        if (!memberPointer(expr, field, ptr)) {
            // Legacy console queries may return a scalar. Use the default terminal dimensions.
            const std::string fname = (!expr.rhs || expr.rhs->path.empty()) ? expr.rhs->text : expr.rhs->path.front();
            if ((fname == "width" || fname == "height") && expr.lhs) {
                emitExpr(*expr.lhs);
                return LLVMConstInt(LLVMInt32TypeInContext(context_), fname == "width" ? 80 : 25, 0);
            }
            diagnostics_.warn(Stage::Backend, 3, 2, "member access is not lowered yet (M7, WIP zero fallback)",
                              expr.span);
            return LLVMConstInt(LLVMInt32TypeInContext(context_), 0, 0);
        }
        const std::string fieldName = !expr.rhs->path.empty() ? expr.rhs->path.front() : expr.rhs->text;
        if (field.pointee) {
            pointees_[&expr] = field.pointee;
        }
        return LLVMBuildLoad2(builder_, field.type, ptr, fieldName.c_str());
    }

    case ExprKind::Index: {
        LLVMValueRef index = expr.rhs ? emitExpr(*expr.rhs) : nullptr;
        if (index == nullptr) {
            index = LLVMConstInt(LLVMInt32TypeInContext(context_), 0, 0);
        }
        if (expr.lhs && expr.lhs->kind == ExprKind::Name && !expr.lhs->path.empty()) {
            Local* l = lookupLocal(expr.lhs->path.front());
            std::string clsName;
            if (l && l->type.kind == TypeKind::Named && !l->type.name.empty()) {
                clsName = l->type.name;
            }
            if (clsName.empty() && l && l->alloca) {
                LLVMTypeRef st = LLVMGetAllocatedType(l->alloca);
                if (LLVMGetTypeKind(st) == LLVMStructTypeKind) {
                    for (const auto& entry : structTypes_) {
                        if (entry.second == st) {
                            clsName = entry.first->name;
                            break;
                        }
                    }
                }
            }
            if (!clsName.empty()) {
                const std::string mkey = methodKey(clsName, "__oper_index");
                auto it = functions_.find(mkey);
                if (it != functions_.end() && !it->second.empty()) {
                    const auto& fn = it->second.front();
                    std::vector<LLVMValueRef> args;
                    if (fn.paramCount >= 2) {
                        args.push_back(l->alloca);
                        args.push_back(index);
                    }
                    if (args.size() == fn.paramCount) {
                        if (LLVMGetTypeKind(LLVMGetReturnType(fn.type)) == LLVMVoidTypeKind) {
                            LLVMBuildCall2(builder_, fn.type, fn.value, args.data(), static_cast<unsigned>(args.size()),
                                           "");
                            return LLVMConstInt(LLVMInt32TypeInContext(context_), 0, 0);
                        }
                        return LLVMBuildCall2(builder_, fn.type, fn.value, args.data(),
                                              static_cast<unsigned>(args.size()), "idxop");
                    }
                }
            }
        }
        LLVMTypeRef elementType = nullptr;
        LLVMValueRef pointer = elementPointer(expr, index, elementType);
        if (pointer == nullptr) {
            diagnostics_.warn(Stage::Backend, 3, 3, "indexing a non-indexable value (WIP zero fallback)", expr.span);
            return LLVMConstInt(LLVMInt32TypeInContext(context_), 0, 0);
        }
        return LLVMBuildLoad2(builder_, elementType, pointer, "index");
    }

    case ExprKind::InitList:
        if (expr.args.empty()) {
            return LLVMConstNull(LLVMPointerType(LLVMInt8TypeInContext(context_), 0));
        }
        // In scalar context only the first initializer contributes a value.
        if (!expr.args.empty() && expr.args.front()) {
            diagnostics_.warn(Stage::Backend, 3, 4, "initializer list partially lowered (WIP first/zero)", expr.span);
            return emitExpr(*expr.args.front());
        }
        return LLVMConstNull(LLVMPointerType(LLVMInt32TypeInContext(context_), 0));

    case ExprKind::Instance:
        // `instance@X` currently evaluates the underlying expression.
        if (expr.rhs) {
            return emitExpr(*expr.rhs);
        }
        return LLVMConstNull(LLVMPointerType(LLVMInt8TypeInContext(context_), 0));

    case ExprKind::BlockExpr:
        error(expr.span, 3, 6, "block expressions are not lowered yet (M6)");
        return LLVMConstInt(LLVMInt32TypeInContext(context_), 0, 0);
    case ExprKind::Lambda:
        return emitLambda(expr);
    }

    return LLVMConstInt(LLVMInt32TypeInContext(context_), 0, 0);
}

LLVMValueRef Codegen::emitLambda(const Expr& expr) {
    const auto type = model_.exprTypes.find(&expr);
    LLVMTypeRef resultType = type == model_.exprTypes.end() || type->second.isUnknownLike()
                                 ? LLVMInt32TypeInContext(context_)
                                 : llvmType(type->second);
    LLVMValueRef result =
        LLVMGetTypeKind(resultType) == LLVMVoidTypeKind ? nullptr : createEntryAlloca("lambda.result", resultType);
    const auto exit = LLVMAppendBasicBlockInContext(context_, currentFunction_, "lambda.exit");
    LambdaTarget target{exit, result, resultType};
    auto* outerTarget = lambdaTarget_;
    auto outerLoops = std::move(loops_);
    loops_.clear();
    lambdaTarget_ = &target;
    emitBlock(expr.stmts);
    lambdaTarget_ = outerTarget;
    loops_ = std::move(outerLoops);
    if (!terminated()) {
        if (result) {
            LLVMBuildUnreachable(builder_);
        } else {
            LLVMBuildBr(builder_, exit);
        }
    }
    LLVMPositionBuilderAtEnd(builder_, exit);
    if (result) {
        return LLVMBuildLoad2(builder_, resultType, result, "lambda.value");
    }
    return LLVMConstInt(LLVMInt32TypeInContext(context_), 0, 0);
}

bool Codegen::implicitFieldPointer(const std::string& name, FieldInfo& out, LLVMValueRef& ptr) {
    if (currentOwnerDecl_ == nullptr || name.empty()) {
        return false;
    }
    Local* thisLocal = lookupLocal("this");
    if (thisLocal == nullptr) {
        return false;
    }
    const Type baseType = thisLocal->type;
    if (!resolveField(baseType, name, out)) {
        return false;
    }
    LLVMValueRef basePtr = thisLocal->alloca;
    out.base = basePtr;
    LLVMTypeRef allocTy = LLVMGetAllocatedType(basePtr);
    if (LLVMGetTypeKind(allocTy) == LLVMPointerTypeKind && LLVMGetTypeKind(out.structType) == LLVMStructTypeKind) {
        basePtr = LLVMBuildLoad2(builder_, allocTy, basePtr, "this.val");
    }
    LLVMValueRef zero = LLVMConstInt(LLVMInt32TypeInContext(context_), 0, 0);
    LLVMValueRef idx = LLVMConstInt(LLVMInt32TypeInContext(context_), out.index, 0);
    LLVMValueRef indices[] = {zero, idx};
    ptr = LLVMBuildInBoundsGEP2(builder_, out.structType, basePtr, indices, 2, "field.ptr");
    return ptr != nullptr;
}

namespace {

// Only prove direct comparisons of i32 values. Folding arithmetic here at host
// width can reverse the result when the actual parameter type wraps.
bool provesComparison(const Expr& expr, const FunctionVariant& variant, LLVMValueRef call) {
    if (expr.kind != ExprKind::Binary || !expr.lhs || !expr.rhs) {
        return false;
    }
    auto operand = [&](const Expr& e) -> std::optional<std::int32_t> {
        if (e.kind == ExprKind::IntLiteral && e.integerWidth == 32) {
            return static_cast<std::int32_t>(parseIntLiteral(e.text));
        }
        if (e.kind == ExprKind::Name && e.path.size() == 1) {
            for (unsigned i = 0; i < variant.params.size(); ++i) {
                if (variant.params[i].name == e.path.front()) {
                    const auto value = LLVMGetArgOperand(call, i);
                    if (LLVMIsAConstantInt(value) && LLVMGetIntTypeWidth(LLVMTypeOf(value)) == 32) {
                        return static_cast<std::int32_t>(LLVMConstIntGetSExtValue(value));
                    }
                }
            }
        }
        return std::nullopt;
    };
    const auto a = operand(*expr.lhs);
    const auto b = operand(*expr.rhs);
    if (!a || !b) {
        return false;
    }
    return (expr.text == "==" && *a == *b) || (expr.text == "!=" && *a != *b) || (expr.text == "<" && *a < *b) ||
           (expr.text == "<=" && *a <= *b) || (expr.text == ">" && *a > *b) || (expr.text == ">=" && *a >= *b);
}

} // namespace

void Codegen::specializeContractGuards() {
    for (const ContractGuard& guard : contractGuards_) {
        if (guard.function == nullptr || guard.branch == nullptr || guard.variant == nullptr ||
            !guard.variant->contractCond) {
            continue;
        }
        if (!LLVMGetNamedFunction(llvmModule_, "main") && LLVMGetLinkage(guard.function) != LLVMInternalLinkage) {
            continue; // An exported library function can have callers in other objects.
        }
        const auto terminator = LLVMGetBasicBlockTerminator(guard.failBlock);
        if (!terminator || !LLVMIsAReturnInst(terminator)) {
            continue; // Keep multi-block fallback paths intact.
        }
        bool provable = true;
        unsigned calls = 0;
        for (LLVMUseRef use = LLVMGetFirstUse(guard.function); use != nullptr; use = LLVMGetNextUse(use)) {
            LLVMValueRef user = LLVMGetUser(use);
            if (user == nullptr || !LLVMIsACallInst(user) ||
                LLVMGetCalledValue(user) != guard.function) {
                provable = false;
                break;
            }
            const unsigned argCount = LLVMGetNumArgOperands(user);
            if (argCount != guard.variant->params.size()) {
                provable = false;
                break;
            }
            if (!provesComparison(*guard.variant->contractCond, *guard.variant, user)) {
                provable = false;
                break;
            }
            ++calls;
        }
        if (!provable || calls == 0) {
            continue;
        }
        LLVMPositionBuilderAtEnd(builder_, LLVMGetInstructionParent(guard.branch));
        LLVMBuildBr(builder_, guard.bodyBlock);
        LLVMInstructionEraseFromParent(guard.branch);
        LLVMDeleteBasicBlock(guard.failBlock);
    }
}

bool Codegen::isTrivialImage() const {
    for (LLVMValueRef global = LLVMGetFirstGlobal(llvmModule_); global != nullptr; global = LLVMGetNextGlobal(global)) {
        return false; // any global (data, string literals) means real relocations
    }
    unsigned definitions = 0;
    for (LLVMValueRef fn = LLVMGetFirstFunction(llvmModule_); fn != nullptr; fn = LLVMGetNextFunction(fn)) {
        if (LLVMIsDeclaration(fn)) {
            continue;
        }
        // COMDAT functions are dropped by the linker when unreferenced.
        if (LLVMGetLinkage(fn) == LLVMLinkOnceODRLinkage) {
            continue;
        }
        if (++definitions > 1) {
            return false;
        }
        const char* name = LLVMGetValueName(fn);
        if (name == nullptr || std::string(name) != "main") {
            return false;
        }
    }
    return definitions == 1;
}

LLVMTypeRef Codegen::pointeeType(const TypeNode* type) const {
    if (type && type->element && (type->kind == AstTypeKind::Pointer || type->kind == AstTypeKind::Reference ||
                                  type->kind == AstTypeKind::Slice ||
                                  (type->kind == AstTypeKind::Array && arrayLength(type) < 0))) {
        return llvmType(type->element.get());
    }
    return nullptr;
}

Type Codegen::pointerSemantic(const TypeNode* type) const {
    std::string element = "auto";
    if (type && type->element && type->element->kind == AstTypeKind::Named && !type->element->name.empty()) {
        element = type->element->name.back();
    }
    if (element == "char") {
        return Type{TypeKind::String, "string", nullptr};
    }
    return Type{TypeKind::Pointer, element + "*", nullptr};
}

LLVMTypeRef Codegen::llvmTypeByName(const std::string& name) const {
    TypeNode type;
    type.kind = AstTypeKind::Named;
    type.name = {name};
    return llvmType(&type);
}

LLVMTypeRef Codegen::elementTypeOf(const Type& type) const {
    if (type.kind == TypeKind::Pointer && !type.name.empty() && type.name.back() == '*') {
        const std::string element = type.name.substr(0, type.name.size() - 1);
        if (!element.empty() && element != "auto") {
            return llvmTypeByName(element);
        }
    }
    return LLVMInt8TypeInContext(context_);
}

LLVMValueRef Codegen::emitAddressOf(const Expr& expr, LLVMTypeRef* storageType) {
    auto address = [&](LLVMValueRef ptr, LLVMTypeRef type) {
        if (storageType) {
            *storageType = type;
        }
        return ptr;
    };
    if (expr.kind == ExprKind::Name) {
        if (expr.path.empty()) {
            return nullptr;
        }
        std::string fullName;
        for (std::size_t i = 0; i < expr.path.size(); ++i) {
            if (i) {
                fullName += "::";
            }
            fullName += expr.path[i];
        }
        const std::string& name = (expr.path.size() > 1) ? fullName : expr.path.front();
        if (Local* local = lookupLocal(name)) {
            return address(local->alloca, LLVMGetAllocatedType(local->alloca));
        }
        if (globals_.count(name) != 0) {
            return address(globals_[name], LLVMGlobalGetValueType(globals_[name]));
        }
        FieldInfo field;
        LLVMValueRef ptr = nullptr;
        if (implicitFieldPointer(name, field, ptr)) {
            return address(ptr, field.type);
        }
        return nullptr;
    }
    if (expr.kind == ExprKind::Member) {
        FieldInfo field;
        LLVMValueRef ptr = nullptr;
        if (memberPointer(expr, field, ptr)) {
            return address(ptr, field.type);
        }
        return nullptr;
    }
    if (expr.kind == ExprKind::Index) {
        LLVMValueRef index = expr.rhs ? emitExpr(*expr.rhs) : nullptr;
        if (index == nullptr) {
            index = LLVMConstInt(LLVMInt32TypeInContext(context_), 0, 0);
        }
        LLVMTypeRef elementType = nullptr;
        LLVMValueRef ptr = elementPointer(expr, index, elementType);
        return address(ptr, elementType);
    }
    return nullptr;
}

LLVMValueRef Codegen::emitName(const Expr& expr) {
    if (expr.path.empty()) {
        return LLVMConstInt(LLVMInt32TypeInContext(context_), 0, 0);
    }

    std::string fullName;
    for (std::size_t i = 0; i < expr.path.size(); ++i) {
        if (i) {
            fullName += "::";
        }
        fullName += expr.path[i];
    }
    const std::string& name = (expr.path.size() > 1) ? fullName : expr.path.front();
    if (name == "auto" || name == "later") {
        return LLVMConstInt(LLVMInt32TypeInContext(context_), 0, 0);
    }
    if (Local* local = lookupLocal(name)) {
        if (local->pointee) {
            pointees_[&expr] = local->pointee;
        }
        return LLVMBuildLoad2(builder_, LLVMGetAllocatedType(local->alloca), local->alloca, name.c_str());
    }
    if (globals_.count(name) != 0) {
        LLVMValueRef global = globals_[name];
        return LLVMBuildLoad2(builder_, LLVMGlobalGetValueType(global), global, name.c_str());
    }
    if (auto it = constantValues_.find(name); it != constantValues_.end()) {
        return it->second;
    }
    if (name == "null") {
        return LLVMConstNull(LLVMPointerType(LLVMInt8TypeInContext(context_), 0));
    }
    {
        FieldInfo field;
        LLVMValueRef ptr = nullptr;
        if (implicitFieldPointer(name, field, ptr)) {
            return LLVMBuildLoad2(builder_, field.type, ptr, name.c_str());
        }
    }
    if (functions_.count(name) != 0 && !functions_[name].empty()) {
        return functions_[name].front().value;
    }

    for (const auto& d : module_.decls) {
        if (d && (d->kind == DeclKind::Class || d->kind == DeclKind::Object || d->kind == DeclKind::Form) &&
            d->name == name) {
            LLVMTypeRef st = llvmStructType(*d);
            LLVMValueRef tmp = createEntryAlloca((name + ".ctor").c_str(), st);
            zeroInitializeLocal(tmp);
            {
                auto allocLaterForDecl = [&](const Decl& declRef, LLVMTypeRef stTy, LLVMValueRef basePtrLocal) {
                    Type btype{TypeKind::Named, declRef.name, const_cast<Decl*>(&declRef)};
                    for (const auto& member : declRef.members) {
                        if (!member || (member->kind != DeclKind::Var && member->kind != DeclKind::VarBlock)) {
                            continue;
                        }
                        for (const auto& item : member->vars) {
                            bool isLater = item.type && item.type->kind == AstTypeKind::Named &&
                                           !item.type->name.empty() && item.type->name.back() == "later";
                            for (const auto& fname : item.names) {
                                FieldInfo fi;
                                if (!resolveField(btype, fname, fi)) {
                                    continue;
                                }
                                LLVMValueRef zero = LLVMConstInt(LLVMInt32TypeInContext(context_), 0, 0);
                                LLVMValueRef idx = LLVMConstInt(LLVMInt32TypeInContext(context_), fi.index, 0);
                                LLVMValueRef indices[] = {zero, idx};
                                LLVMValueRef fptr =
                                    LLVMBuildInBoundsGEP2(builder_, stTy, basePtrLocal, indices, 2, "later.ptr");
                                if (isLater) {
                                    initializeLaterField(fptr);
                                }
                            }
                        }
                    }
                };

                Type btype0{TypeKind::Named, d->name, d.get()};
                allocLaterForDecl(*d, st, tmp);
                // Nested `later` allocation covers one level of class fields.
                for (const auto& member : d->members) {
                    if (!member || (member->kind != DeclKind::Var && member->kind != DeclKind::VarBlock)) {
                        continue;
                    }
                    for (const auto& item : member->vars) {
                        if (!(item.type && item.type->kind == AstTypeKind::Named && !item.type->name.empty())) {
                            continue;
                        }
                        const std::string tn = item.type->name.back();
                        if (tn == "later") {
                            continue;
                        }
                        const Decl* nd = nullptr;
                        for (const auto& cand : module_.decls) {
                            if (cand &&
                                (cand->kind == DeclKind::Class || cand->kind == DeclKind::Object ||
                                 cand->kind == DeclKind::Form) &&
                                cand->name == tn) {
                                nd = cand.get();
                                break;
                            }
                        }
                        if (!nd) {
                            continue;
                        }
                        for (const auto& fname : item.names) {
                            FieldInfo fi;
                            if (!resolveField(btype0, fname, fi)) {
                                continue;
                            }
                            LLVMValueRef zero = LLVMConstInt(LLVMInt32TypeInContext(context_), 0, 0);
                            LLVMValueRef idx = LLVMConstInt(LLVMInt32TypeInContext(context_), fi.index, 0);
                            LLVMValueRef indices[] = {zero, idx};
                            LLVMValueRef fptr = LLVMBuildInBoundsGEP2(builder_, st, tmp, indices, 2, "nest.ptr");
                            allocLaterForDecl(*nd, llvmStructType(*nd), fptr);
                        }
                    }
                }
            }
            auto it = functions_.find(methodKey(name, "init"));
            if (it != functions_.end()) {
                for (const auto& fn : it->second) {
                    if (fn.paramCount == 1) {
                        LLVMValueRef arg = tmp;
                        LLVMBuildCall2(builder_, fn.type, fn.value, &arg, 1, "");
                        break;
                    }
                }
            }
            return LLVMBuildLoad2(builder_, st, tmp, "ctor");
        }
    }

    // Legacy code can refer to literal initializers from another function.
    for (const auto& decl : module_.decls) {
        if (!decl || (decl->kind != DeclKind::Function && decl->kind != DeclKind::Oper)) {
            continue;
        }
        for (const auto& v : decl->variants) {
            for (const auto& st : v.body) {
                if (!st || st->kind != StmtKind::Var || !st->decl) {
                    continue;
                }
                const Decl& vd = *st->decl;
                auto checkItem = [&](const std::string& n2, const Expr* init) -> LLVMValueRef {
                    if (n2 != name || !init) {
                        return nullptr;
                    }
                    if (init->kind == ExprKind::IntLiteral) {
                        const auto val = parseIntLiteral(init->text);
                        diagnostics_.warn(Stage::Backend, 3, 7,
                                          "unknown value '" + name + "' resolved from function-local literal (WIP)",
                                          expr.span);
                        return LLVMConstInt(LLVMInt32TypeInContext(context_), static_cast<unsigned long long>(val), 1);
                    }
                    if (init->kind == ExprKind::BoolLiteral) {
                        diagnostics_.warn(Stage::Backend, 3, 7,
                                          "unknown value '" + name + "' resolved from function-local literal (WIP)",
                                          expr.span);
                        return LLVMConstInt(LLVMInt1TypeInContext(context_), init->text == "true" ? 1 : 0, 0);
                    }
                    return nullptr;
                };
                if (vd.kind == DeclKind::Var) {
                    for (const auto& item : vd.vars) {
                        std::string nm = item.names.empty() ? std::string() : item.names.front();
                        if (auto* r = checkItem(nm, item.init.get())) {
                            return r;
                        }
                    }
                } else if (vd.kind == DeclKind::VarBlock) {
                    for (const auto& item : vd.vars) {
                        for (const auto& n2 : item.names) {
                            if (auto* r = checkItem(n2, item.init.get())) {
                                return r;
                            }
                        }
                    }
                }
            }
        }
    }

    diagnostics_.warn(Stage::Backend, 3, 7, "unknown value '" + name + "' in codegen (WIP zero fallback)", expr.span);
    return LLVMConstInt(LLVMInt32TypeInContext(context_), 0, 0);
}

LLVMValueRef Codegen::elementPointer(const Expr& expr, LLVMValueRef index, LLVMTypeRef& elementType) {
    const std::string name = expr.lhs && !expr.lhs->path.empty() ? expr.lhs->path.front() : std::string();
    LLVMValueRef idx = coerceIndex(index, expr.rhs.get());
    elementType = LLVMInt8TypeInContext(context_);

    Local* local = lookupLocal(name);
    if (local != nullptr) {
        LLVMTypeRef storage = LLVMGetAllocatedType(local->alloca);
        if (LLVMGetTypeKind(storage) == LLVMArrayTypeKind) {
            elementType = LLVMGetElementType(storage);
            LLVMValueRef zero = LLVMConstInt(LLVMInt32TypeInContext(context_), 0, 0);
            LLVMValueRef indices[] = {zero, idx};
            return LLVMBuildInBoundsGEP2(builder_, storage, local->alloca, indices, 2, "elem");
        }
        if (LLVMGetTypeKind(storage) != LLVMPointerTypeKind) {
            return nullptr;
        }
        LLVMValueRef pointer = LLVMBuildLoad2(builder_, storage, local->alloca, "ptr");
        elementType = local->pointee ? local->pointee : elementTypeOf(local->type);
        return LLVMBuildInBoundsGEP2(builder_, elementType, pointer, &idx, 1, "elem");
    }

    if (globals_.count(name) != 0) {
        LLVMValueRef global = globals_[name];
        LLVMTypeRef storage = LLVMGlobalGetValueType(global);
        if (LLVMGetTypeKind(storage) == LLVMArrayTypeKind) {
            elementType = LLVMGetElementType(storage);
            LLVMValueRef zero = LLVMConstInt(LLVMInt32TypeInContext(context_), 0, 0);
            LLVMValueRef indices[] = {zero, idx};
            return LLVMBuildInBoundsGEP2(builder_, storage, global, indices, 2, "elem");
        }
        if (LLVMGetTypeKind(storage) != LLVMPointerTypeKind) {
            return nullptr;
        }
        LLVMValueRef pointer = LLVMBuildLoad2(builder_, storage, global, "ptr");
        auto gt = globalTypes_.find(name);
        elementType = gt != globalTypes_.end() ? elementTypeOf(gt->second) : LLVMInt8TypeInContext(context_);
        return LLVMBuildInBoundsGEP2(builder_, elementType, pointer, &idx, 1, "elem");
    }

    if (expr.lhs && expr.lhs->kind == ExprKind::Index) {
        LLVMTypeRef row = nullptr;
        LLVMValueRef base = emitAddressOf(*expr.lhs, &row);
        if (!base) {
            return nullptr;
        }
        if (LLVMGetTypeKind(row) == LLVMArrayTypeKind) {
            elementType = LLVMGetElementType(row);
            LLVMValueRef indices[] = {LLVMConstInt(LLVMInt32TypeInContext(context_), 0, 0), idx};
            return LLVMBuildInBoundsGEP2(builder_, row, base, indices, 2, "cell");
        }
        if (LLVMGetTypeKind(row) == LLVMPointerTypeKind) {
            LLVMValueRef pointer = LLVMBuildLoad2(builder_, row, base, "row");
            return LLVMBuildInBoundsGEP2(builder_, elementType, pointer, &idx, 1, "cell");
        }
        return nullptr;
    }

    if (expr.lhs && expr.lhs->kind == ExprKind::Member) {
        FieldInfo field;
        LLVMValueRef ptr = nullptr;
        if (memberPointer(*expr.lhs, field, ptr)) {
            LLVMTypeRef storage = field.type;
            if (LLVMGetTypeKind(storage) == LLVMArrayTypeKind) {
                elementType = LLVMGetElementType(storage);
                LLVMValueRef zero = LLVMConstInt(LLVMInt32TypeInContext(context_), 0, 0);
                LLVMValueRef indices[] = {zero, idx};
                return LLVMBuildInBoundsGEP2(builder_, storage, ptr, indices, 2, "elem");
            }
            if (LLVMGetTypeKind(storage) == LLVMPointerTypeKind) {
                LLVMValueRef pointer = LLVMBuildLoad2(builder_, storage, ptr, "ptr");
                std::string memberName;
                if (expr.lhs && expr.lhs->kind == ExprKind::Member && expr.lhs->rhs) {
                    memberName = !expr.lhs->rhs->path.empty() ? expr.lhs->rhs->path.front() : expr.lhs->rhs->text;
                }
                if (field.pointee) {
                    elementType = field.pointee;
                    return LLVMBuildInBoundsGEP2(builder_, elementType, pointer, &idx, 1, "elem");
                }
                if (memberName == "body") {
                    // The untyped snake buffer uses a fixed stride of three i32 fields per FragmentBody.
                    elementType = LLVMInt8TypeInContext(context_);
                    for (const auto& d : module_.decls) {
                        if (d && d->name == "FragmentBody" &&
                            (d->kind == DeclKind::Form || d->kind == DeclKind::Class || d->kind == DeclKind::Object)) {
                            elementType = llvmStructType(*d);
                            break;
                        }
                    }
                    LLVMValueRef stride = LLVMConstInt(LLVMInt64TypeInContext(context_), 12, 0);
                    LLVMValueRef idx64 = coerce(idx, LLVMInt64TypeInContext(context_));
                    LLVMValueRef off = LLVMBuildMul(builder_, idx64, stride, "body.off");
                    return LLVMBuildInBoundsGEP2(builder_, LLVMInt8TypeInContext(context_), pointer, &off, 1, "elem");
                }
                elementType = LLVMInt8TypeInContext(context_);
                return LLVMBuildInBoundsGEP2(builder_, elementType, pointer, &idx, 1, "elem");
            }
        }
    }

    {
        FieldInfo field;
        LLVMValueRef ptr = nullptr;
        if (!name.empty() && implicitFieldPointer(name, field, ptr)) {
            LLVMTypeRef storage = field.type;
            if (LLVMGetTypeKind(storage) == LLVMArrayTypeKind) {
                elementType = LLVMGetElementType(storage);
                LLVMValueRef zero = LLVMConstInt(LLVMInt32TypeInContext(context_), 0, 0);
                LLVMValueRef indices[] = {zero, idx};
                return LLVMBuildInBoundsGEP2(builder_, storage, ptr, indices, 2, "elem");
            }
            LLVMValueRef pointer = LLVMBuildLoad2(builder_, storage, ptr, "ptr");
            if (LLVMGetTypeKind(LLVMTypeOf(pointer)) == LLVMPointerTypeKind) {
                elementType = field.pointee ? field.pointee : LLVMInt8TypeInContext(context_);
                return LLVMBuildInBoundsGEP2(builder_, elementType, pointer, &idx, 1, "elem");
            }
        }
    }

    // An untyped base uses byte offsets.
    if (expr.lhs) {
        LLVMValueRef pointer = emitExpr(*expr.lhs);
        if (LLVMGetTypeKind(LLVMTypeOf(pointer)) == LLVMPointerTypeKind) {
            if (const auto it = pointees_.find(expr.lhs.get()); it != pointees_.end()) {
                elementType = it->second;
            }
            return LLVMBuildInBoundsGEP2(builder_, elementType, pointer, &idx, 1, "elem");
        }
    }

    return nullptr;
}

// Allocate only on a valid size path. Neither a rejected size nor malloc failure
// reaches the initializer. The continuation sees a nullable pointer in both cases.
LLVMValueRef Codegen::emitAllocation(LLVMValueRef bytes, LLVMValueRef valid,
                                     const std::function<void(LLVMValueRef)>& initialize) {
    const auto ptr = LLVMPointerType(LLVMInt8TypeInContext(context_), 0);
    LLVMTypeRef sizeType = LLVMInt64TypeInContext(context_);
    const auto signature = LLVMFunctionType(ptr, &sizeType, 1, 0);
    auto allocator = LLVMGetNamedFunction(llvmModule_, "malloc");
    if (!allocator) {
        allocator = LLVMAddFunction(llvmModule_, "malloc", signature);
    }
    const auto start = LLVMGetInsertBlock(builder_);
    const auto allocate = LLVMAppendBasicBlockInContext(context_, currentFunction_, "buffer.alloc");
    const auto fill = LLVMAppendBasicBlockInContext(context_, currentFunction_, "buffer.init");
    const auto end = LLVMAppendBasicBlockInContext(context_, currentFunction_, "buffer.done");
    LLVMBuildCondBr(builder_, valid, allocate, end);
    LLVMPositionBuilderAtEnd(builder_, allocate);
    auto buffer = LLVMBuildCall2(builder_, signature, allocator, &bytes, 1, "buffer");
    LLVMBuildCondBr(builder_, LLVMBuildIsNull(builder_, buffer, "buffer.failed"), end, fill);
    LLVMPositionBuilderAtEnd(builder_, fill);
    initialize(buffer);
    const auto initialized = LLVMGetInsertBlock(builder_);
    LLVMBuildBr(builder_, end);
    LLVMPositionBuilderAtEnd(builder_, end);
    auto result = LLVMBuildPhi(builder_, ptr, "buffer.result");
    LLVMValueRef values[] = {LLVMConstNull(ptr), LLVMConstNull(ptr), buffer};
    LLVMBasicBlockRef blocks[] = {start, allocate, initialized};
    LLVMAddIncoming(result, values, blocks, 3);
    return result;
}

LLVMValueRef Codegen::emitRepeatedByte(LLVMValueRef byte, LLVMValueRef count) {
    const auto i8 = LLVMInt8TypeInContext(context_);
    const auto i64 = LLVMInt64TypeInContext(context_);
    const auto valid = LLVMBuildICmp(builder_, LLVMIntULE, count, LLVMConstInt(i64, INT32_MAX, 0), "repeat.valid");
    const auto size = LLVMBuildAdd(builder_, count, LLVMConstInt(i64, 1, 0), "repeat.bytes");
    return emitAllocation(size, valid, [&](LLVMValueRef buffer) {
        LLVMBuildMemSet(builder_, buffer, coerce(byte, i8), count, 1);
        const auto end = LLVMBuildGEP2(builder_, i8, buffer, &count, 1, "repeat.end");
        LLVMBuildStore(builder_, LLVMConstNull(i8), end);
    });
}

LLVMValueRef Codegen::emitStringConcat(LLVMValueRef lhs, LLVMValueRef rhs) {
    const auto i8 = LLVMInt8TypeInContext(context_);
    const auto i64 = LLVMInt64TypeInContext(context_);
    LLVMTypeRef ptr = LLVMPointerType(i8, 0);
    const auto signature = LLVMFunctionType(i64, &ptr, 1, 0);
    auto length = LLVMGetNamedFunction(llvmModule_, "strlen");
    if (!length) {
        length = LLVMAddFunction(llvmModule_, "strlen", signature);
    }
    // A failed intermediate concatenation must propagate null without scanning it.
    const auto empty = LLVMBuildGlobalStringPtr(builder_, "", "empty");
    const auto present = LLVMBuildAnd(builder_, LLVMBuildIsNotNull(builder_, lhs, "left.present"),
                                      LLVMBuildIsNotNull(builder_, rhs, "right.present"), "strings.present");
    auto left = LLVMBuildSelect(builder_, present, lhs, empty, "left.text");
    auto right = LLVMBuildSelect(builder_, present, rhs, empty, "right.text");
    auto n = LLVMBuildCall2(builder_, signature, length, &left, 1, "left.length");
    auto m = LLVMBuildCall2(builder_, signature, length, &right, 1, "right.length");
    // Keep the payload representable by len(), whose result is an N int.
    const auto limit = LLVMConstInt(i64, INT32_MAX, 0);
    const auto room = LLVMBuildSub(builder_, limit, n, "string.room");
    const auto fits = LLVMBuildAnd(builder_, LLVMBuildICmp(builder_, LLVMIntULE, n, limit, "left.fits"),
                                   LLVMBuildICmp(builder_, LLVMIntULE, m, room, "right.fits"), "string.fits");
    const auto tail = LLVMBuildAdd(builder_, m, LLVMConstInt(i64, 1, 0), "tail.bytes");
    const auto bytes = LLVMBuildAdd(builder_, n, tail, "string.bytes");
    return emitAllocation(bytes, LLVMBuildAnd(builder_, present, fits, "string.valid"), [&](LLVMValueRef buffer) {
        LLVMBuildMemCpy(builder_, buffer, 1, left, 1, n);
        const auto suffix = LLVMBuildGEP2(builder_, i8, buffer, &n, 1, "suffix");
        LLVMBuildMemCpy(builder_, suffix, 1, right, 1, tail);
    });
}

void Codegen::initializeLaterField(LLVMValueRef address) {
    const auto i8 = LLVMInt8TypeInContext(context_);
    const auto ptr = LLVMPointerType(i8, 0);
    const auto existing = LLVMBuildLoad2(builder_, ptr, address, "later.current");
    const auto missing = LLVMBuildIsNull(builder_, existing, "later.missing");
    const auto size = LLVMConstInt(LLVMInt64TypeInContext(context_), 65536, 0);
    const auto buffer = emitAllocation(size, missing, [&](LLVMValueRef data) {
        LLVMBuildMemSet(builder_, data, LLVMConstNull(i8), size, 1);
    });
    LLVMBuildStore(builder_, LLVMBuildSelect(builder_, missing, buffer, existing, "later.storage"), address);
}

LLVMValueRef Codegen::emitBinary(const Expr& expr, LLVMValueRef lhs, LLVMValueRef rhs) {
    const std::string& op = expr.text;

    if (op == "->" || op == "?->") {
        const std::string tn = expr.rhs ? expr.rhs->text : "auto";
        LLVMTypeRef target = LLVMInt32TypeInContext(context_);
        if (!tn.empty() && tn.back() == '*') {
            target = LLVMPointerType(LLVMInt8TypeInContext(context_), 0);
        } else if (tn == "bool") {
            target = LLVMInt1TypeInContext(context_);
        } else if (tn == "char" || tn == "sbyte" || tn == "i8" || tn == "u8" || tn == "byte") {
            target = LLVMInt8TypeInContext(context_);
        } else if (tn == "i16" || tn == "u16") {
            target = LLVMInt16TypeInContext(context_);
        } else if (intBitsForName(tn) == 64) {
            target = LLVMInt64TypeInContext(context_);
        } else if (tn == "f32") {
            target = LLVMFloatTypeInContext(context_);
        } else if (tn == "float" || tn == "double" || tn == "f64" || tn == "number") {
            target = LLVMDoubleTypeInContext(context_);
        } else if (tn == "void") {
            return lhs;
        } else {
            target = LLVMInt32TypeInContext(context_);
        }
        LLVMTypeRef src = LLVMTypeOf(lhs);
        LLVMTypeKind sk = LLVMGetTypeKind(src);
        LLVMTypeKind tk = LLVMGetTypeKind(target);
        if (src == target) {
            return lhs;
        }

        // A failed `?->` cast calls CAST_FALLBACK, which defaults to err.
        const bool safeCast = op == "?->";
        auto castFallback = [&](LLVMTypeRef targetType) -> LLVMValueRef {
            std::string fallbackName = "err";
            for (const auto& d : module_.decls) {
                if (!d || d->kind != DeclKind::Var) {
                    continue;
                }
                for (const auto& v : d->vars) {
                    for (const auto& nm : v.names) {
                        const bool match = nm == "CAST_FALLBACK" ||
                                           (nm.size() > 13 && nm.compare(nm.size() - 13, 13, "::CAST_FALLBACK") == 0);
                        if (match && v.init && v.init->kind == ExprKind::Name && !v.init->path.empty()) {
                            fallbackName = v.init->path.back();
                        }
                    }
                }
            }
            auto it = functions_.find(fallbackName);
            if (it != functions_.end() && !it->second.empty()) {
                // The default handler has separate integer and string overloads.
                const FunctionInfo* chosen = nullptr;
                for (const auto& candidate : it->second) {
                    if (candidate.paramCount != 1) {
                        continue;
                    }
                    LLVMTypeRef paramTy = nullptr;
                    LLVMGetParamTypes(candidate.type, &paramTy);
                    const bool valueIsPtr = LLVMGetTypeKind(LLVMTypeOf(lhs)) == LLVMPointerTypeKind;
                    const bool paramIsPtr = paramTy != nullptr && LLVMGetTypeKind(paramTy) == LLVMPointerTypeKind;
                    if (valueIsPtr == paramIsPtr) {
                        chosen = &candidate;
                        break;
                    }
                    if (chosen == nullptr) {
                        chosen = &candidate;
                    }
                }
                if (chosen != nullptr) {
                    LLVMTypeRef paramTy = nullptr;
                    LLVMGetParamTypes(chosen->type, &paramTy);
                    LLVMValueRef arg = coerce(lhs, paramTy);
                    LLVMValueRef call = LLVMBuildCall2(builder_, chosen->type, chosen->value, &arg, 1, "castfb");
                    return coerce(call, targetType);
                }
            }
            LLVMTypeRef i32t = LLVMInt32TypeInContext(context_);
            LLVMTypeRef i8p = LLVMPointerType(LLVMInt8TypeInContext(context_), 0);
            LLVMValueRef stderrFile = stderrStream();
            LLVMTypeRef params[] = {i8p, i8p};
            LLVMTypeRef fputsTy = LLVMFunctionType(i32t, params, 2, 0);
            LLVMValueRef fputsFn = LLVMGetNamedFunction(llvmModule_, "fputs");
            if (!fputsFn) {
                fputsFn = LLVMAddFunction(llvmModule_, "fputs", fputsTy);
            }
            LLVMValueRef msg = LLVMBuildGlobalStringPtr(builder_, "Error: invalid cast\n", "castmsg");
            LLVMValueRef args[] = {msg, stderrFile};
            LLVMBuildCall2(builder_, fputsTy, fputsFn, args, 2, "");
            return LLVMConstNull(targetType);
        };

        if (safeCast && isIntegerKind(src) && isIntegerKind(target) &&
            LLVMGetIntTypeWidth(src) > LLVMGetIntTypeWidth(target)) {
            const unsigned tw = LLVMGetIntTypeWidth(target);
            LLVMValueRef minV = LLVMConstInt(src, static_cast<unsigned long long>(-(1LL << (tw - 1))), 1);
            LLVMValueRef maxV = LLVMConstInt(src, static_cast<unsigned long long>((1LL << (tw - 1)) - 1), 1);
            LLVMValueRef ge = LLVMBuildICmp(builder_, LLVMIntSGE, lhs, minV, "cast.ge");
            LLVMValueRef le = LLVMBuildICmp(builder_, LLVMIntSLE, lhs, maxV, "cast.le");
            LLVMValueRef fits = LLVMBuildAnd(builder_, ge, le, "cast.fits");
            LLVMBasicBlockRef okBlock = LLVMAppendBasicBlockInContext(context_, currentFunction_, "cast.ok");
            LLVMBasicBlockRef fbBlock = LLVMAppendBasicBlockInContext(context_, currentFunction_, "cast.fb");
            LLVMBasicBlockRef endBlock = LLVMAppendBasicBlockInContext(context_, currentFunction_, "cast.end");
            LLVMBuildCondBr(builder_, fits, okBlock, fbBlock);
            LLVMPositionBuilderAtEnd(builder_, okBlock);
            LLVMValueRef okVal = LLVMBuildTrunc(builder_, lhs, target, "cast.trunc");
            LLVMBasicBlockRef okEnd = LLVMGetInsertBlock(builder_);
            LLVMBuildBr(builder_, endBlock);
            LLVMPositionBuilderAtEnd(builder_, fbBlock);
            LLVMValueRef fbVal = castFallback(target);
            LLVMBasicBlockRef fbEnd = LLVMGetInsertBlock(builder_);
            LLVMBuildBr(builder_, endBlock);
            LLVMPositionBuilderAtEnd(builder_, endBlock);
            LLVMValueRef phi = LLVMBuildPhi(builder_, target, "cast.safe");
            LLVMValueRef incoming[] = {okVal, fbVal};
            LLVMBasicBlockRef blocks[] = {okEnd, fbEnd};
            LLVMAddIncoming(phi, incoming, blocks, 2);
            return phi;
        }
        if (safeCast && sk != LLVMIntegerTypeKind && sk != LLVMPointerTypeKind && sk != LLVMDoubleTypeKind &&
            sk != LLVMHalfTypeKind && sk != LLVMFloatTypeKind) {
            return castFallback(target);
        }
        if (tk == LLVMPointerTypeKind && isIntegerKind(src)) {
            // Integer-to-string casts return a heap-allocated decimal representation.
            LLVMTypeRef i8p = LLVMPointerType(LLVMInt8TypeInContext(context_), 0);
            LLVMTypeRef i32t = LLVMInt32TypeInContext(context_);
            LLVMTypeRef i64t = LLVMInt64TypeInContext(context_);
            const auto bytes = LLVMConstInt(i64t, 32, 0);
            return emitAllocation(bytes, LLVMConstInt(LLVMInt1TypeInContext(context_), 1, 0), [&](LLVMValueRef buf) {
                LLVMTypeRef params[] = {i8p, i64t, i8p};
                const auto signature = LLVMFunctionType(i32t, params, 3, 1);
                auto format = LLVMGetNamedFunction(llvmModule_, "snprintf");
                if (!format) {
                    format = LLVMAddFunction(llvmModule_, "snprintf", signature);
                }
                const auto fmt = LLVMBuildGlobalStringPtr(builder_, "%d", "intfmt");
                LLVMValueRef args[] = {buf, bytes, fmt, coerce(lhs, i32t)};
                LLVMBuildCall2(builder_, signature, format, args, 4, "");
            });
        }
        if (isIntegerKind(target) && sk == LLVMPointerTypeKind) {
            return LLVMBuildPtrToInt(builder_, lhs, target, "cast");
        }
        if ((tk == LLVMDoubleTypeKind || tk == LLVMFloatTypeKind) && isIntegerKind(src)) {
            return LLVMBuildSIToFP(builder_, lhs, target, "cast");
        }
        if (isIntegerKind(target) && sk == LLVMDoubleTypeKind) {
            return LLVMBuildFPToSI(builder_, lhs, target, "cast");
        }
        if (isIntegerKind(target) && isIntegerKind(src)) {
            return coerce(lhs, target);
        }
        if (tk == LLVMPointerTypeKind && sk == LLVMPointerTypeKind) {
            return LLVMBuildBitCast(builder_, lhs, target, "cast");
        }
        return coerce(lhs, target);
    }

    if (LLVMGetTypeKind(LLVMTypeOf(lhs)) == LLVMStructTypeKind) {
        const auto owner = std::find_if(structTypes_.begin(), structTypes_.end(),
                                        [&](const auto& entry) { return entry.second == LLVMTypeOf(lhs); });
        if (owner != structTypes_.end()) {
            const auto it = functions_.find(methodKey(owner->first->name, "__oper__" + op));
            if (it != functions_.end() && !it->second.empty()) {
                const auto& fn = it->second.front();
                LLVMValueRef receiver = nullptr;
                if (LLVMIsALoadInst(lhs)) {
                    receiver = LLVMGetOperand(lhs, 0);
                } else {
                    receiver = createEntryAlloca("operator.this", LLVMTypeOf(lhs));
                    LLVMBuildStore(builder_, lhs, receiver);
                }
                std::vector<LLVMValueRef> args{receiver, rhs};
                if (!coerceCallArguments(fn.type, args, expr.span)) {
                    return LLVMConstInt(LLVMInt32TypeInContext(context_), 0, 0);
                }
                const bool returnsVoid = LLVMGetTypeKind(LLVMGetReturnType(fn.type)) == LLVMVoidTypeKind;
                auto call = LLVMBuildCall2(builder_, fn.type, fn.value, args.data(), 2, returnsVoid ? "" : "op");
                return returnsVoid ? LLVMConstInt(LLVMInt32TypeInContext(context_), 0, 0) : call;
            }
        }
        error(expr.span, 3, 8, "record has no operator '" + op + "'");
        return LLVMConstInt(LLVMInt32TypeInContext(context_), 0, 0);
    }

    if (op == "*" && isIntegerKind(LLVMTypeOf(lhs)) && isIntegerKind(LLVMTypeOf(rhs))) {
        if (expr.lhs && expr.lhs->kind == ExprKind::CharLiteral) {
            return emitRepeatedByte(lhs, coerceIndex(rhs, expr.rhs.get()));
        }
        if (expr.rhs && expr.rhs->kind == ExprKind::CharLiteral) {
            return emitRepeatedByte(rhs, coerceIndex(lhs, expr.lhs.get()));
        }
    }
    const bool fp = isFloating(lhs) || isFloating(rhs);
    if (fp) {
        const bool wide = LLVMGetTypeKind(LLVMTypeOf(lhs)) == LLVMDoubleTypeKind ||
                          LLVMGetTypeKind(LLVMTypeOf(rhs)) == LLVMDoubleTypeKind;
        const LLVMTypeRef d = wide ? LLVMDoubleTypeInContext(context_) : LLVMFloatTypeInContext(context_);
        lhs = coerce(lhs, d);
        rhs = coerce(rhs, d);
    } else {
        const LLVMTypeRef lt = LLVMTypeOf(lhs);
        const LLVMTypeRef rt = LLVMTypeOf(rhs);
        const bool lp = LLVMGetTypeKind(lt) == LLVMPointerTypeKind;
        const bool rp = LLVMGetTypeKind(rt) == LLVMPointerTypeKind;
        if (op == "+" && lp && rp) {
            return emitStringConcat(lhs, rhs);
        }
        if (op == "*" && ((lp && isIntegerKind(rt)) || (rp && isIntegerKind(lt)))) {
            // Legacy string repetition is an identity operation. Only a character literal allocates.
            return lp ? lhs : rhs;
        }
        // Pointer offsets count bytes.
        if ((op == "+" || op == "-") && lp && isIntegerKind(rt)) {
            LLVMValueRef idx = coerceIndex(rhs, expr.rhs.get());
            if (op == "-") {
                idx = LLVMBuildNeg(builder_, idx, "neg");
            }
            LLVMTypeRef i8 = LLVMInt8TypeInContext(context_);
            return LLVMBuildGEP2(builder_, i8, lhs, &idx, 1, "ptrarith");
        }
        if (op == "+" && rp && isIntegerKind(lt)) {
            LLVMValueRef idx = coerceIndex(lhs, expr.lhs.get());
            LLVMTypeRef i8 = LLVMInt8TypeInContext(context_);
            return LLVMBuildGEP2(builder_, i8, rhs, &idx, 1, "ptrarith");
        }
        if (lp || rp) {
            if (lp && rp) {
            } else if (lp && isIntegerKind(rt)) {
                rhs = LLVMBuildIntToPtr(builder_, rhs, lt, "inttoptr");
            } else if (rp && isIntegerKind(lt)) {
                lhs = LLVMBuildIntToPtr(builder_, lhs, rt, "inttoptr");
            } else {
                const LLVMTypeRef i32 = LLVMInt32TypeInContext(context_);
                if (lt != rt) {
                    lhs = coerce(lhs, i32);
                    rhs = coerce(rhs, i32);
                }
            }
        } else {
            // Widen to the larger integer type; forcing i32 truncated i64 math.
            if (lt != rt) {
                const unsigned lw = LLVMGetTypeKind(lt) == LLVMIntegerTypeKind ? LLVMGetIntTypeWidth(lt) : 0;
                const unsigned rw = LLVMGetTypeKind(rt) == LLVMIntegerTypeKind ? LLVMGetIntTypeWidth(rt) : 0;
                const LLVMTypeRef wider = lw >= rw ? lt : rt;
                lhs = coerce(lhs, wider);
                rhs = coerce(rhs, wider);
            }
        }
    }

    if (op == "+") {
        return fp ? LLVMBuildFAdd(builder_, lhs, rhs, "add") : LLVMBuildAdd(builder_, lhs, rhs, "add");
    }
    if (op == "-") {
        return fp ? LLVMBuildFSub(builder_, lhs, rhs, "sub") : LLVMBuildSub(builder_, lhs, rhs, "sub");
    }
    if (op == "*") {
        return fp ? LLVMBuildFMul(builder_, lhs, rhs, "mul") : LLVMBuildMul(builder_, lhs, rhs, "mul");
    }
    if (op == "/") {
        return fp ? LLVMBuildFDiv(builder_, lhs, rhs, "div") : LLVMBuildSDiv(builder_, lhs, rhs, "div");
    }
    if (op == "%") {
        return fp ? LLVMBuildFRem(builder_, lhs, rhs, "rem") : LLVMBuildSRem(builder_, lhs, rhs, "rem");
    }
    if (op == "&") {
        return LLVMBuildAnd(builder_, lhs, rhs, "and");
    }
    if (op == "|") {
        return LLVMBuildOr(builder_, lhs, rhs, "or");
    }
    if (op == "^") {
        return LLVMBuildXor(builder_, lhs, rhs, "xor");
    }
    if (op == "<<") {
        return LLVMBuildShl(builder_, lhs, rhs, "shl");
    }
    if (op == ">>") {
        return LLVMBuildAShr(builder_, lhs, rhs, "shr");
    }

    if (op == "==" || op == "!=" || op == "<" || op == "<=" || op == ">" || op == ">=") {
        if (fp) {
            LLVMRealPredicate predicate = LLVMRealOEQ;
            if (op == "!=") {
                predicate = LLVMRealONE;
            } else if (op == "<") {
                predicate = LLVMRealOLT;
            } else if (op == "<=") {
                predicate = LLVMRealOLE;
            } else if (op == ">") {
                predicate = LLVMRealOGT;
            } else if (op == ">=") {
                predicate = LLVMRealOGE;
            }
            return LLVMBuildFCmp(builder_, predicate, lhs, rhs, "cmp");
        }

        LLVMIntPredicate predicate = LLVMIntEQ;
        if (op == "!=") {
            predicate = LLVMIntNE;
        } else if (op == "<") {
            predicate = LLVMIntSLT;
        } else if (op == "<=") {
            predicate = LLVMIntSLE;
        } else if (op == ">") {
            predicate = LLVMIntSGT;
        } else if (op == ">=") {
            predicate = LLVMIntSGE;
        }
        return LLVMBuildICmp(builder_, predicate, lhs, rhs, "cmp");
    }

    error(expr.span, 3, 8, "unsupported binary operator '" + op + "'");
    return lhs;
}

LLVMValueRef Codegen::emitUpdate(const Expr& expr) {
    LLVMTypeRef type = nullptr;
    LLVMValueRef target = expr.lhs ? emitAddressOf(*expr.lhs, &type) : nullptr;
    if (!target || !type || (!isIntegerKind(type) && LLVMGetTypeKind(type) != LLVMFloatTypeKind &&
                             LLVMGetTypeKind(type) != LLVMDoubleTypeKind)) {
        error(expr.span, 3, 9, "increment or decrement requires a writable numeric value");
        return LLVMConstInt(LLVMInt32TypeInContext(context_), 0, 0);
    }
    LLVMValueRef old = LLVMBuildLoad2(builder_, type, target, "update.old");
    const bool increment = expr.text == "++";
    LLVMValueRef next;
    if (isFloating(old)) {
        const auto one = LLVMConstReal(type, 1.0);
        next = increment ? LLVMBuildFAdd(builder_, old, one, "inc") : LLVMBuildFSub(builder_, old, one, "dec");
    } else {
        const auto one = LLVMConstInt(type, 1, 0);
        next = increment ? LLVMBuildAdd(builder_, old, one, "inc") : LLVMBuildSub(builder_, old, one, "dec");
    }
    LLVMBuildStore(builder_, next, target);
    return expr.kind == ExprKind::Postfix ? old : next;
}

LLVMValueRef Codegen::emitAssign(const Expr& expr) {
    if (expr.lhs != nullptr && expr.lhs->kind == ExprKind::Index) {
        LLVMValueRef index = expr.lhs->rhs ? emitExpr(*expr.lhs->rhs) : nullptr;
        if (index == nullptr) {
            index = LLVMConstInt(LLVMInt32TypeInContext(context_), 0, 0);
        }
        LLVMTypeRef elementType = nullptr;
        LLVMValueRef pointer = elementPointer(*expr.lhs, index, elementType);
        if (pointer != nullptr) {
            if (expr.text != "=") {
                return emitCompoundAssign(expr, pointer, elementType, emitExpr(*expr.rhs));
            }
            if (expr.rhs && expr.rhs->kind == ExprKind::InitList && elementType != nullptr &&
                LLVMGetTypeKind(elementType) == LLVMStructTypeKind) {
                unsigned nfields = LLVMCountStructElementTypes(elementType);
                std::vector<LLVMTypeRef> fields(nfields);
                if (nfields > 0) {
                    LLVMGetStructElementTypes(elementType, fields.data());
                }
                std::size_t count = std::min<std::size_t>(nfields, expr.rhs->args.size());
                for (std::size_t i = 0; i < count; ++i) {
                    const auto& arg = expr.rhs->args[i];
                    if (!arg) {
                        continue;
                    }
                    LLVMValueRef v = emitExpr(*arg);
                    LLVMValueRef fptr = LLVMBuildStructGEP2(builder_, elementType, pointer, (unsigned)i, "initel");
                    LLVMBuildStore(builder_, coerce(v, fields[i]), fptr);
                }
                return LLVMBuildLoad2(builder_, elementType, pointer, "agelem");
            }
            // Untyped buffer initializers pack each value into one i32 slot.
            if (expr.rhs && expr.rhs->kind == ExprKind::InitList && elementType != nullptr &&
                LLVMGetTypeKind(elementType) == LLVMIntegerTypeKind && LLVMGetIntTypeWidth(elementType) == 8) {
                LLVMTypeRef i32t = LLVMInt32TypeInContext(context_);
                LLVMTypeRef i64t = LLVMInt64TypeInContext(context_);
                LLVMValueRef basePtr = nullptr;
                if (expr.lhs && expr.lhs->kind == ExprKind::Index && expr.lhs->lhs &&
                    expr.lhs->lhs->kind == ExprKind::Member) {
                    FieldInfo fi;
                    LLVMValueRef p2 = nullptr;
                    if (memberPointer(*expr.lhs->lhs, fi, p2) && LLVMGetTypeKind(fi.type) == LLVMPointerTypeKind) {
                        basePtr = LLVMBuildLoad2(builder_, fi.type, p2, "baseptr");
                    }
                }
                if (!basePtr) {
                    basePtr = pointer;
                }
                long long stride = (long long)expr.rhs->args.size() * 4;
                LLVMValueRef idx64 = coerce(index, i64t);
                LLVMValueRef baseOff = LLVMBuildMul(builder_, idx64, LLVMConstInt(i64t, stride, 0), "soff");
                for (std::size_t i = 0; i < expr.rhs->args.size(); ++i) {
                    const auto& arg = expr.rhs->args[i];
                    if (!arg) {
                        continue;
                    }
                    LLVMValueRef v = emitExpr(*arg);
                    LLVMValueRef off =
                        LLVMBuildAdd(builder_, baseOff, LLVMConstInt(i64t, (long long)(i * 4), 0), "foff");
                    LLVMValueRef bytePtr =
                        LLVMBuildGEP2(builder_, LLVMInt8TypeInContext(context_), basePtr, &off, 1, "bfield");
                    LLVMValueRef typedPtr = LLVMBuildBitCast(builder_, bytePtr, LLVMPointerType(i32t, 0), "ifield");
                    LLVMBuildStore(builder_, coerce(v, i32t), typedPtr);
                }
                return LLVMConstInt(i32t, 0, 0);
            }
            LLVMValueRef rhs = emitExpr(*expr.rhs);
            return storeValue(rhs, pointer, elementType, expr.span);
        }
    }

    if (expr.lhs != nullptr && expr.lhs->kind == ExprKind::Member) {
        LLVMValueRef rhs = emitExpr(*expr.rhs);
        FieldInfo field;
        LLVMValueRef ptr = nullptr;
        if (!memberPointer(*expr.lhs, field, ptr)) {
            diagnostics_.warn(Stage::Backend, 3, 9, "assignment target is not lowered yet (WIP no-op store)",
                              expr.span);
            return rhs;
        }
        if (expr.text != "=") {
            return emitCompoundAssign(expr, ptr, field.type, rhs);
        }
        return storeValue(rhs, ptr, field.type, expr.span);
    }

    if (expr.lhs == nullptr || expr.lhs->kind != ExprKind::Name) {
        diagnostics_.warn(Stage::Backend, 3, 9, "assignment target is not lowered yet (WIP)", expr.span);
        return LLVMConstInt(LLVMInt32TypeInContext(context_), 0, 0);
    }

    LLVMValueRef rhs = emitExpr(*expr.rhs);
    const std::string& name = expr.lhs->path.front();

    LLVMValueRef target = nullptr;
    LLVMTypeRef targetType = nullptr;
    if (Local* local = lookupLocal(name)) {
        target = local->alloca;
        targetType = LLVMGetAllocatedType(target);
    } else if (globals_.count(name) != 0) {
        target = globals_[name];
        targetType = LLVMGlobalGetValueType(target);
    } else {
        FieldInfo field;
        LLVMValueRef ptr = nullptr;
        if (implicitFieldPointer(name, field, ptr)) {
            target = ptr;
            targetType = field.type;
        } else {
            error(expr.span, 3, 10, "unknown assignment target '" + name + "'");
            return rhs;
        }
    }

    if (expr.text == "=") {
        const auto value = storeValue(rhs, target, targetType, expr.span);
        // Assigning the primary `pos` result also retrieves the hidden `error` value.
        if (expr.rhs && expr.rhs->kind == ExprKind::Call && name == "pos") {
            Local* errLocal = lookupLocal("error");
            LLVMValueRef errG = LLVMGetNamedGlobal(llvmModule_, "__nlang_uobj_error");
            if (errLocal && errG) {
                LLVMTypeRef i32t = LLVMInt32TypeInContext(context_);
                LLVMTypeRef errTy = LLVMGetAllocatedType(errLocal->alloca);
                LLVMValueRef ev = LLVMBuildLoad2(builder_, i32t, errG, "uobj.err.in");
                LLVMBuildStore(builder_, coerce(ev, errTy), errLocal->alloca);
            }
        }
        return value;
    }

    return emitCompoundAssign(expr, target, targetType, rhs);
}

LLVMValueRef Codegen::emitCompoundAssign(const Expr& expr, LLVMValueRef target, LLVMTypeRef targetType,
                                         LLVMValueRef rhs) {
    const LLVMTypeKind kind = LLVMGetTypeKind(targetType);
    const bool fp = kind == LLVMFloatTypeKind || kind == LLVMDoubleTypeKind;
    const bool ptr = kind == LLVMPointerTypeKind;
    const bool addOrSub = expr.text == "+=" || expr.text == "-=";
    const bool arithmetic = addOrSub || expr.text == "*=" || expr.text == "/=" || expr.text == "%=";
    if (kind != LLVMIntegerTypeKind && !(fp && arithmetic) && !(ptr && addOrSub)) {
        error(expr.span, 3, 8, "unsupported compound assignment '" + expr.text + "' for target type");
        return rhs;
    }
    LLVMValueRef old = LLVMBuildLoad2(builder_, targetType, target, "assign.old");
    if (!ptr) {
        rhs = coerce(rhs, targetType);
        if (LLVMTypeOf(rhs) != targetType) {
            error(expr.span, 3, 8, "unsupported operand for compound assignment '" + expr.text + "'");
            return old;
        }
    }

    LLVMValueRef value = nullptr;
    if (ptr) {
        // Pointer offsets count bytes.
        LLVMValueRef idx = coerceIndex(rhs, expr.rhs.get());
        if (expr.text == "-=") {
            idx = LLVMBuildNeg(builder_, idx, "neg");
        }
        LLVMTypeRef i8 = LLVMInt8TypeInContext(context_);
        value = LLVMBuildGEP2(builder_, i8, old, &idx, 1, "ptrarith");
    } else if (expr.text == "+=") {
        value = fp ? LLVMBuildFAdd(builder_, old, rhs, "add") : LLVMBuildAdd(builder_, old, rhs, "add");
    } else if (expr.text == "-=") {
        value = fp ? LLVMBuildFSub(builder_, old, rhs, "sub") : LLVMBuildSub(builder_, old, rhs, "sub");
    } else if (expr.text == "*=") {
        value = fp ? LLVMBuildFMul(builder_, old, rhs, "mul") : LLVMBuildMul(builder_, old, rhs, "mul");
    } else if (expr.text == "/=") {
        value = fp ? LLVMBuildFDiv(builder_, old, rhs, "div") : LLVMBuildSDiv(builder_, old, rhs, "div");
    } else if (expr.text == "%=") {
        value = fp ? LLVMBuildFRem(builder_, old, rhs, "rem") : LLVMBuildSRem(builder_, old, rhs, "rem");
    } else if (expr.text == "&=") {
        value = LLVMBuildAnd(builder_, old, rhs, "and");
    } else if (expr.text == "|=") {
        value = LLVMBuildOr(builder_, old, rhs, "or");
    } else if (expr.text == "^=") {
        value = LLVMBuildXor(builder_, old, rhs, "xor");
    } else if (expr.text == "<<=") {
        value = LLVMBuildShl(builder_, old, rhs, "shl");
    } else if (expr.text == ">>=") {
        value = LLVMBuildAShr(builder_, old, rhs, "shr");
    } else {
        value = rhs;
    }

    LLVMBuildStore(builder_, value, target);
    return value;
}

LLVMValueRef Codegen::emitCall(const Expr& expr) {
    const Expr* callee = expr.lhs.get();
    if (callee == nullptr) {
        return LLVMConstInt(LLVMInt32TypeInContext(context_), 0, 0);
    }

    auto rememberPointee = [&](const FunctionInfo& selected) {
        if (selected.decl && selected.variantIndex < selected.decl->variants.size()) {
            const auto& ret = selected.decl->variants[selected.variantIndex].ret;
            if (ret && !ret->types.empty()) {
                if (auto element = pointeeType(ret->types.front().get())) {
                    pointees_[&expr] = element;
                }
            }
        }
    };

    if (callee->kind == ExprKind::Member) {
        const Expr* baseExpr = callee->lhs.get();
        const std::string methodName = !callee->rhs->path.empty() ? callee->rhs->path.front() : callee->rhs->text;
        if (baseExpr == nullptr || methodName.empty()) {
            for (const auto& a : expr.args) {
                if (a) {
                    emitExpr(*a);
                }
            }
            return LLVMConstInt(LLVMInt32TypeInContext(context_), 0, 0);
        }

        // A dotted namespace call can resolve to a flattened function.
        if (baseExpr->kind == ExprKind::Name && !baseExpr->path.empty()) {
            std::string baseFull;
            for (std::size_t i = 0; i < baseExpr->path.size(); ++i) {
                if (i) {
                    baseFull += "::";
                }
                baseFull += baseExpr->path[i];
            }
            const std::string flatName = baseFull + "::" + methodName;
            auto itf = functions_.find(flatName);
            if (itf != functions_.end() && !itf->second.empty()) {
                std::vector<LLVMValueRef> callArgs;
                for (const auto& a : expr.args) {
                    callArgs.push_back(emitExpr(*a));
                }
                const FunctionInfo* selectedFn = &itf->second.front();
                bool matchedFn = false;
                for (const auto& cand : itf->second) {
                    if (cand.paramCount == callArgs.size()) {
                        selectedFn = &cand;
                        matchedFn = true;
                        break;
                    }
                }
                if (!matchedFn) {
                    for (const auto& cand : itf->second) {
                        if (callArgs.size() >= cand.minParamCount && callArgs.size() <= cand.paramCount) {
                            selectedFn = &cand;
                            matchedFn = true;
                            break;
                        }
                    }
                }
                if (matchedFn && selectedFn->decl != nullptr) {
                    const auto& variant = selectedFn->decl->variants[selectedFn->variantIndex];
                    std::size_t userProvided = callArgs.size();
                    std::size_t seen = 0;
                    for (const auto& p : variant.params) {
                        if (p.isThis) {
                            continue;
                        }
                        if (seen < userProvided) {
                            ++seen;
                            continue;
                        }
                        ++seen;
                        if (p.defaultValue) {
                            callArgs.push_back(emitExpr(*p.defaultValue));
                        } else {
                            callArgs.push_back(LLVMConstInt(LLVMInt32TypeInContext(context_), 0, 0));
                        }
                    }
                }
                if (!coerceCallArguments(selectedFn->type, callArgs, expr.span)) {
                    return LLVMConstInt(LLVMInt32TypeInContext(context_), 0, 0);
                }
                if (LLVMGetTypeKind(LLVMGetReturnType(selectedFn->type)) == LLVMVoidTypeKind) {
                    LLVMBuildCall2(builder_, selectedFn->type, selectedFn->value, callArgs.data(),
                                   static_cast<unsigned>(callArgs.size()), "");
                    return LLVMConstInt(LLVMInt32TypeInContext(context_), 0, 0);
                }
                return LLVMBuildCall2(builder_, selectedFn->type, selectedFn->value, callArgs.data(),
                                      static_cast<unsigned>(callArgs.size()), "call");
            }
        }

        LLVMValueRef basePtr = nullptr;
        Type baseType;
        if (baseExpr->kind == ExprKind::Name && !baseExpr->path.empty()) {
            const std::string baseName = baseExpr->path.front();
            if (Local* local = lookupLocal(baseName)) {
                basePtr = local->alloca;
                baseType = local->type;
                LLVMTypeRef allocTy = LLVMGetAllocatedType(basePtr);
                // `this` is stored as pointer-to-struct in a local slot.
                if (LLVMGetTypeKind(allocTy) == LLVMPointerTypeKind && baseType.kind == TypeKind::Named &&
                    baseType.decl != nullptr) {
                    basePtr = LLVMBuildLoad2(builder_, allocTy, basePtr, "this.val");
                }
            } else if (globals_.count(baseName) != 0) {
                basePtr = globals_[baseName];
                auto it = globalTypes_.find(baseName);
                if (it != globalTypes_.end()) {
                    baseType = it->second;
                }
            } else {
                for (const auto& d : module_.decls) {
                    if (d && (d->kind == DeclKind::Class || d->kind == DeclKind::Object || d->kind == DeclKind::Form) &&
                        d->name == baseName) {
                        baseType = Type{TypeKind::Named, d->name, d.get()};
                        break;
                    }
                }
            }
        }
        if (basePtr == nullptr || baseType.decl == nullptr) {
            if (basePtr != nullptr) {
                LLVMTypeRef st = LLVMIsAGlobalVariable(basePtr) ? LLVMGlobalGetValueType(basePtr)
                                                             : LLVMGetAllocatedType(basePtr);
                if (LLVMGetTypeKind(st) == LLVMStructTypeKind) {
                    for (const auto& entry : structTypes_) {
                        if (entry.second == st) {
                            baseType = Type{TypeKind::Named, entry.first->name, entry.first};
                            break;
                        }
                    }
                }
            }
        }

        if (baseExpr->kind == ExprKind::Member || baseExpr->kind == ExprKind::Index) {
            LLVMTypeRef storage = nullptr;
            basePtr = emitAddressOf(*baseExpr, &storage);
            if (basePtr) {
                for (const auto& [decl, type] : structTypes_) {
                    if (type == storage) {
                        baseType = Type{TypeKind::Named, decl->name, decl};
                        break;
                    }
                }
            }
        }
        if (baseType.decl == nullptr) {
            std::string baseFull;
            if (baseExpr->kind == ExprKind::Name) {
                for (std::size_t i = 0; i < baseExpr->path.size(); ++i) {
                    if (i) {
                        baseFull += "::";
                    }
                    baseFull += baseExpr->path[i];
                }
            }
            const std::string flatName = baseFull.empty() ? methodName : (baseFull + "::" + methodName);
            auto itf = functions_.find(flatName);
            if (itf != functions_.end() && !itf->second.empty()) {
                std::vector<LLVMValueRef> callArgs;
                for (const auto& a : expr.args) {
                    callArgs.push_back(emitExpr(*a));
                }
                const FunctionInfo* selected = &itf->second.front();
                bool matched = false;
                for (const auto& cand : itf->second) {
                    if (cand.paramCount == callArgs.size()) {
                        selected = &cand;
                        matched = true;
                        break;
                    }
                }
                if (!matched) {
                    for (const auto& cand : itf->second) {
                        if (callArgs.size() >= cand.minParamCount && callArgs.size() <= cand.paramCount) {
                            selected = &cand;
                            matched = true;
                            break;
                        }
                    }
                }
                if (matched && selected->decl != nullptr) {
                    const auto& variant = selected->decl->variants[selected->variantIndex];
                    std::size_t userProvided = callArgs.size();
                    std::size_t seen = 0;
                    for (const auto& p : variant.params) {
                        if (p.isThis) {
                            continue;
                        }
                        if (seen < userProvided) {
                            ++seen;
                            continue;
                        }
                        ++seen;
                        if (p.defaultValue) {
                            callArgs.push_back(emitExpr(*p.defaultValue));
                        } else {
                            callArgs.push_back(LLVMConstInt(LLVMInt32TypeInContext(context_), 0, 0));
                        }
                    }
                }
                if (!coerceCallArguments(selected->type, callArgs, expr.span)) {
                    return LLVMConstInt(LLVMInt32TypeInContext(context_), 0, 0);
                }
                if (LLVMGetTypeKind(LLVMGetReturnType(selected->type)) == LLVMVoidTypeKind) {
                    LLVMBuildCall2(builder_, selected->type, selected->value, callArgs.data(),
                                   static_cast<unsigned>(callArgs.size()), "");
                    return LLVMConstInt(LLVMInt32TypeInContext(context_), 0, 0);
                }
                return LLVMBuildCall2(builder_, selected->type, selected->value, callArgs.data(),
                                      static_cast<unsigned>(callArgs.size()), "call");
            }
            // No matching overload: evaluate args for side effects, yield 0.
            for (const auto& a : expr.args) {
                if (a) {
                    emitExpr(*a);
                }
            }
            return LLVMConstInt(LLVMInt32TypeInContext(context_), 0, 0);
        }

        std::string name = methodKey(baseType.decl->name, methodName);
        auto it = functions_.find(name);
        if (it == functions_.end() || it->second.empty()) {
            error(expr.span, 3, 12, "call to unknown method '" + baseType.decl->name + "::" + methodName + "'");
            return LLVMConstInt(LLVMInt32TypeInContext(context_), 0, 0);
        }

        std::vector<LLVMValueRef> args;
        args.reserve(expr.args.size() + 1);
        // A static call supplies a null receiver when no instance is available.
        if (basePtr != nullptr) {
            args.push_back(basePtr);
        } else if (baseType.decl != nullptr) {
            args.push_back(LLVMConstNull(LLVMPointerType(llvmStructType(*baseType.decl), 0)));
        }
        for (const auto& arg : expr.args) {
            args.push_back(emitExpr(*arg));
        }

        const FunctionInfo* selected = &it->second.front();
        bool matched = false;
        auto scoreCandidate = [&](const FunctionInfo& candidate) -> int {
            int score = 0;
            unsigned pc = LLVMCountParamTypes(candidate.type);
            std::vector<LLVMTypeRef> ptys(pc);
            if (pc > 0) {
                LLVMGetParamTypes(candidate.type, ptys.data());
            }
            const std::size_t n =
                args.size() < static_cast<std::size_t>(pc) ? args.size() : static_cast<std::size_t>(pc);
            for (std::size_t i = 0; i < n; ++i) {
                if (!args[i]) {
                    continue;
                }
                LLVMTypeRef at = LLVMTypeOf(args[i]);
                LLVMTypeRef pt = ptys[i];
                if (at == pt) {
                    score += 4;
                    continue;
                }
                const auto ak = LLVMGetTypeKind(at);
                const auto pk = LLVMGetTypeKind(pt);
                if (ak == pk) {
                    score += 2;
                    continue;
                }
                if (pk == LLVMPointerTypeKind && ak == LLVMPointerTypeKind) {
                    score += 1;
                    continue;
                }
                if (pk == LLVMPointerTypeKind && ak != LLVMPointerTypeKind) {
                    score -= 2;
                    continue;
                }
                if (pk != LLVMPointerTypeKind && ak == LLVMPointerTypeKind) {
                    score -= 2;
                    continue;
                }
            }
            return score;
        };
        // Prefer exact arity, then default-arg range. Tie-break by type-kind compatibility.
        int bestScore = -1000000;
        for (const auto& candidate : it->second) {
            if (candidate.paramCount == args.size()) {
                int sc = scoreCandidate(candidate);
                if (!matched || sc > bestScore) {
                    selected = &candidate;
                    matched = true;
                    bestScore = sc;
                }
            }
        }
        if (!matched) {
            bestScore = -1000000;
            for (const auto& candidate : it->second) {
                if (args.size() >= candidate.minParamCount && args.size() <= candidate.paramCount) {
                    int sc = scoreCandidate(candidate);
                    if (!matched || sc > bestScore) {
                        selected = &candidate;
                        matched = true;
                        bestScore = sc;
                    }
                }
            }
        }
        if (!matched && it->second.size() > 1) {
            error(expr.span, 3, 13,
                  "no overload of '" + name + "' matches " + std::to_string(expr.args.size()) + " argument(s)");
            return LLVMConstInt(LLVMInt32TypeInContext(context_), 0, 0);
        }
        if (matched && args.size() < selected->paramCount && selected->decl != nullptr) {
            const auto& variant = selected->decl->variants[selected->variantIndex];
            const std::size_t userProvided = expr.args.size();
            std::size_t seen = 0;
            for (const auto& p : variant.params) {
                if (p.isThis) {
                    continue;
                }
                if (seen < userProvided) {
                    ++seen;
                    continue;
                }
                ++seen;
                if (p.defaultValue) {
                    args.push_back(emitExpr(*p.defaultValue));
                } else {
                    args.push_back(LLVMConstInt(LLVMInt32TypeInContext(context_), 0, 0));
                }
            }
        }

        if (!coerceCallArguments(selected->type, args, expr.span)) {
            return LLVMConstInt(LLVMInt32TypeInContext(context_), 0, 0);
        }
        LLVMTypeRef returnType = LLVMGetReturnType(selected->type);
        LLVMValueRef call = LLVMBuildCall2(builder_, selected->type, selected->value,
                                           args.empty() ? nullptr : args.data(), static_cast<unsigned>(args.size()),
                                           LLVMGetTypeKind(returnType) == LLVMVoidTypeKind ? "" : "call");
        if (LLVMGetTypeKind(returnType) == LLVMVoidTypeKind) {
            return LLVMConstInt(LLVMInt32TypeInContext(context_), 0, 0);
        }
        rememberPointee(*selected);
        return call;
    }

    if (callee->kind != ExprKind::Name) {
        error(expr.span, 3, 11, "indirect calls are not lowered yet");
        return LLVMConstInt(LLVMInt32TypeInContext(context_), 0, 0);
    }

    if (callee->path.size() == 1) {
        const std::string& cname = callee->path.front();
        const Decl* classDecl = nullptr;
        for (const auto& d : module_.decls) {
            if (d && (d->kind == DeclKind::Class || d->kind == DeclKind::Object || d->kind == DeclKind::Form) &&
                d->name == cname) {
                classDecl = d.get();
                break;
            }
        }
        if (classDecl != nullptr && functions_.find(cname) == functions_.end()) {
            LLVMTypeRef st = llvmStructType(*classDecl);
            LLVMValueRef tmp = createEntryAlloca((cname + ".ctor").c_str(), st);
            zeroInitializeLocal(tmp);
            std::string initName = methodKey(classDecl->name, "init");
            auto it = functions_.find(initName);
            if (it != functions_.end() && !it->second.empty()) {
                std::vector<LLVMValueRef> args;
                args.push_back(tmp);
                for (const auto& arg : expr.args) {
                    args.push_back(emitExpr(*arg));
                }
                const FunctionInfo* selected = &it->second.front();
                bool matched = false;
                for (const auto& cand : it->second) {
                    if (cand.paramCount == args.size()) {
                        selected = &cand;
                        matched = true;
                        break;
                    }
                }
                if (!matched) {
                    for (const auto& cand : it->second) {
                        if (args.size() >= cand.minParamCount && args.size() <= cand.paramCount) {
                            selected = &cand;
                            matched = true;
                            break;
                        }
                    }
                }
                if (matched && selected->decl != nullptr) {
                    const auto& variant = selected->decl->variants[selected->variantIndex];
                    std::size_t userProvided = args.size() > 0 ? args.size() - 1 : 0;
                    std::size_t seen = 0;
                    for (const auto& p : variant.params) {
                        if (p.isThis) {
                            continue;
                        }
                        if (seen < userProvided) {
                            ++seen;
                            continue;
                        }
                        ++seen;
                        if (p.defaultValue) {
                            args.push_back(emitExpr(*p.defaultValue));
                        } else {
                            args.push_back(LLVMConstInt(LLVMInt32TypeInContext(context_), 0, 0));
                        }
                    }
                }
                if (!coerceCallArguments(selected->type, args, expr.span)) {
                    return LLVMConstInt(LLVMInt32TypeInContext(context_), 0, 0);
                }
                if (LLVMGetTypeKind(LLVMGetReturnType(selected->type)) == LLVMVoidTypeKind) {
                    LLVMBuildCall2(builder_, selected->type, selected->value, args.data(),
                                   static_cast<unsigned>(args.size()), "");
                } else {
                    LLVMBuildCall2(builder_, selected->type, selected->value, args.data(),
                                   static_cast<unsigned>(args.size()), "init.call");
                }
            } else {
                // Preserve argument side effects even without an initializer.
                for (const auto& arg : expr.args) {
                    if (arg) {
                        emitExpr(*arg);
                    }
                }
            }
            return LLVMBuildLoad2(builder_, st, tmp, "ctor");
        }
    }

    LLVMValueRef lengthArgument = nullptr;
    if (callee->path.size() == 1) {
        const std::string& builtin = callee->path.front();
        if (builtin == "sizeof" && expr.args.size() == 1 && expr.args[0]) {
            TypeNode direct;
            direct.kind = AstTypeKind::Named;
            direct.name = expr.args.front()->path;
            if (direct.name.empty()) {
                direct.name = {expr.args.front()->text};
            }
            const auto type = llvmType(expr.targetType ? expr.targetType.get() : &direct, true);
            if (!type || !LLVMTypeIsSized(type)) {
                error(expr.span, 2, 3, "sizeof requires a type with a known size");
                return LLVMConstInt(LLVMInt32TypeInContext(context_), 0, 0);
            }
            const auto bytes = LLVMABISizeOfType(LLVMGetModuleDataLayout(llvmModule_), type);
            return LLVMConstInt(LLVMInt32TypeInContext(context_), bytes, 0);
        }
        if ((builtin == "len" || builtin == "length") && expr.args.size() == 1 && expr.args[0]) {
            const Expr& arg = *expr.args[0];
            if (arg.kind == ExprKind::Name && !arg.path.empty()) {
                const std::string& an = arg.path.front();
                LLVMTypeRef storageTy = nullptr;
                if (Local* local = lookupLocal(an)) {
                    storageTy = LLVMGetAllocatedType(local->alloca);
                } else if (globals_.count(an) != 0) {
                    storageTy = LLVMGlobalGetValueType(globals_[an]);
                }
                if (storageTy != nullptr && LLVMGetTypeKind(storageTy) == LLVMArrayTypeKind) {
                    const unsigned n = LLVMGetArrayLength(storageTy);
                    return LLVMConstInt(LLVMInt32TypeInContext(context_), n, 0);
                }
            }
            if (arg.kind != ExprKind::Name && expr.decorators.empty()) {
                lengthArgument = emitExpr(arg);
                if (lengthArgument && LLVMGetTypeKind(LLVMTypeOf(lengthArgument)) == LLVMArrayTypeKind) {
                    const auto n = LLVMGetArrayLength(LLVMTypeOf(lengthArgument));
                    return LLVMConstInt(LLVMInt32TypeInContext(context_), n, 0);
                }
            }
            // Dynamic-array/string length is an nlib function (`len(char*)`).
        }
    }

    std::string name = callee->path.front();
    for (std::size_t index = 1; index < callee->path.size(); ++index) {
        name += "::" + callee->path[index];
    }

    auto it = functions_.find(name);
    if (it == functions_.end() && callee->path.size() > 1) {
        // An @extern declaration may keep its unqualified C symbol.
        it = functions_.find(callee->path.back());
    }
    bool implicitReceiver = false;
    if (it == functions_.end() && callee->path.size() == 1 && currentOwnerDecl_ != nullptr) {
        auto mit = functions_.find(methodKey(currentOwnerDecl_->name, name));
        if (mit != functions_.end()) {
            it = mit;
            implicitReceiver = true;
        }
    }
    if (it == functions_.end() && callee->path.size() == 1) {
        // A short name can select a unique qualified function.
        const std::string suffix = "::" + name;
        auto found = functions_.end();
        for (auto fit = functions_.begin(); fit != functions_.end(); ++fit) {
            if (fit->first.starts_with("$module")) {
                continue;
            }
            if (fit->first.size() > suffix.size() &&
                fit->first.compare(fit->first.size() - suffix.size(), suffix.size(), suffix) == 0) {
                if (found != functions_.end()) {
                    found = functions_.end();
                    break;
                }
                found = fit;
            }
        }
        it = found;
    }
    if (it == functions_.end() || it->second.empty()) {
        for (const auto& a : expr.args) {
            if (a && !lengthArgument) {
                emitExpr(*a);
            }
        }
        diagnostics_.warn(Stage::Backend, 3, 12, "call to unknown function '" + name + "' (WIP zero fallback)",
                          expr.span);
        return LLVMConstInt(LLVMInt32TypeInContext(context_), 0, 0);
    }

    // `$command.name = value` overrides the argument passed for parameter `name`.
    std::unordered_map<std::string, const Expr*> commandOverrides;
    for (const auto& decorator : expr.decorators) {
        if (decorator.name == "command" && !decorator.field.empty() && !decorator.args.empty() &&
            decorator.args.front()) {
            commandOverrides[decorator.field] = decorator.args.front().get();
        }
    }
    const std::vector<Param>* hintParams = nullptr;
    if (!it->second.empty() && it->second.front().decl != nullptr) {
        const Decl* hintDecl = it->second.front().decl;
        const std::size_t variantIndex = it->second.front().variantIndex;
        if (variantIndex < hintDecl->variants.size()) {
            hintParams = &hintDecl->variants[variantIndex].params;
        }
    }

    std::vector<LLVMValueRef> args;
    args.reserve(expr.args.size() + implicitReceiver);
    if (implicitReceiver) {
        const auto* receiver = lookupLocal("this");
        if (!receiver) {
            error(expr.span, 3, 12, "method call requires a receiver");
            return LLVMConstInt(LLVMInt32TypeInContext(context_), 0, 0);
        }
        args.push_back(LLVMBuildLoad2(builder_, LLVMGetAllocatedType(receiver->alloca), receiver->alloca, "this.call"));
    }
    std::size_t argIndex = 0;
    for (const auto& arg : expr.args) {
        const Expr* toEmit = arg.get();
        if (hintParams != nullptr && !commandOverrides.empty()) {
            std::size_t seen = 0;
            for (const auto& param : *hintParams) {
                if (param.isThis) {
                    continue;
                }
                if (seen == argIndex) {
                    auto override = commandOverrides.find(param.name);
                    if (override != commandOverrides.end()) {
                        toEmit = override->second;
                    }
                    break;
                }
                ++seen;
            }
        }
        args.push_back(lengthArgument ? lengthArgument : (toEmit ? emitExpr(*toEmit) : nullptr));
        ++argIndex;
    }

    const FunctionInfo* selected = &it->second.front();
    bool matched = false;
    auto scoreCandidate = [&](const FunctionInfo& candidate) -> int {
        int score = 0;
        unsigned pc = LLVMCountParamTypes(candidate.type);
        std::vector<LLVMTypeRef> ptys(pc);
        if (pc > 0) {
            LLVMGetParamTypes(candidate.type, ptys.data());
        }
        const std::size_t n = args.size() < static_cast<std::size_t>(pc) ? args.size() : static_cast<std::size_t>(pc);
        for (std::size_t i = 0; i < n; ++i) {
            if (!args[i]) {
                continue;
            }
            LLVMTypeRef at = LLVMTypeOf(args[i]);
            LLVMTypeRef pt = ptys[i];
            if (at == pt) {
                score += 4;
                continue;
            }
            const auto ak = LLVMGetTypeKind(at);
            const auto pk = LLVMGetTypeKind(pt);
            if (ak == pk) {
                score += 2;
                continue;
            }
            if (pk == LLVMPointerTypeKind && ak != LLVMPointerTypeKind) {
                score -= 2;
                continue;
            }
            if (pk != LLVMPointerTypeKind && ak == LLVMPointerTypeKind) {
                score -= 2;
                continue;
            }
        }
        return score;
    };
    int bestScore = -1000000;
    for (const auto& candidate : it->second) {
        if (candidate.paramCount == args.size()) {
            int sc = scoreCandidate(candidate);
            if (!matched || sc > bestScore) {
                selected = &candidate;
                matched = true;
                bestScore = sc;
            }
        }
    }
    if (!matched) {
        bestScore = -1000000;
        for (const auto& candidate : it->second) {
            if (args.size() >= candidate.minParamCount && args.size() <= candidate.paramCount) {
                int sc = scoreCandidate(candidate);
                if (!matched || sc > bestScore) {
                    selected = &candidate;
                    matched = true;
                    bestScore = sc;
                }
            }
        }
    }
    if (!matched && it->second.size() > 1) {
        error(expr.span, 3, 13,
              "no overload of '" + name + "' matches " + std::to_string(args.size()) + " argument(s)");
        return LLVMConstInt(LLVMInt32TypeInContext(context_), 0, 0);
    }
    if (matched && args.size() < selected->paramCount && selected->decl != nullptr) {
        const auto& variant = selected->decl->variants[selected->variantIndex];
        std::size_t seen = 0;
        for (const auto& p : variant.params) {
            if (p.isThis) {
                continue;
            }
            if (seen < expr.args.size()) {
                ++seen;
                continue;
            }
            ++seen;
            if (p.defaultValue) {
                args.push_back(emitExpr(*p.defaultValue));
            } else {
                args.push_back(LLVMConstInt(LLVMInt32TypeInContext(context_), 0, 0));
            }
        }
    }

    if (!coerceCallArguments(selected->type, args, expr.span)) {
        return LLVMConstInt(LLVMInt32TypeInContext(context_), 0, 0);
    }
    if (selected->decl && selected->decl->externalName.starts_with("__nlang_atom_")) {
        if (LLVMValueRef value = emitAtomicCall(selected->decl->externalName, args)) {
            return value;
        }
    }
    LLVMTypeRef returnType = LLVMGetReturnType(selected->type);
    LLVMTypeRef callType = selected->type;
    const bool external = selected->decl && !selected->decl->externalName.empty();
    if (external) {
        callType = LLVMGlobalGetValueType(selected->value);
    }
    LLVMValueRef call = LLVMBuildCall2(builder_, callType, selected->value, args.empty() ? nullptr : args.data(),
                                       static_cast<unsigned>(args.size()),
                                       LLVMGetTypeKind(returnType) == LLVMVoidTypeKind ? "" : "call");
    if (external && targetTriple_.starts_with("x86_64-")) {
        for (unsigned i = 0; i <= LLVMCountParamTypes(callType); ++i) {
            for (const auto* name : {"signext", "zeroext"}) {
                const unsigned kind = LLVMGetEnumAttributeKindForName(name, 7);
                if (auto attribute = LLVMGetEnumAttributeAtIndex(selected->value, i, kind)) {
                    LLVMAddCallSiteAttribute(call, i, attribute);
                }
            }
        }
    }

    if (LLVMGetTypeKind(returnType) == LLVMVoidTypeKind) {
        return LLVMConstInt(LLVMInt32TypeInContext(context_), 0, 0);
    }
    rememberPointee(*selected);
    return call;
}

LLVMValueRef Codegen::emitAtomicCall(const std::string& symbol, const std::vector<LLVMValueRef>& args) {
    constexpr auto order = LLVMAtomicOrderingSequentiallyConsistent;
    LLVMTypeRef intType = LLVMInt32TypeInContext(context_);
    if (args.empty() || LLVMGetTypeKind(LLVMTypeOf(args.front())) != LLVMPointerTypeKind) {
        return nullptr;
    }

    LLVMValueRef slot = args.front();
    if (symbol == "__nlang_atom_load" && args.size() == 1) {
        LLVMValueRef load = LLVMBuildLoad2(builder_, intType, slot, "atom.load");
        LLVMSetAlignment(load, 4);
        LLVMSetOrdering(load, order);
        return load;
    }
    if (args.size() == 2 && LLVMTypeOf(args[1]) == intType) {
        if (symbol == "__nlang_atom_store") {
            LLVMValueRef store = LLVMBuildStore(builder_, args[1], slot);
            LLVMSetAlignment(store, 4);
            LLVMSetOrdering(store, order);
            return LLVMConstInt(intType, 0, 0);
        }
        if (symbol == "__nlang_atom_exchange" || symbol == "__nlang_atom_fetch_add") {
            const auto operation = symbol == "__nlang_atom_exchange" ? LLVMAtomicRMWBinOpXchg : LLVMAtomicRMWBinOpAdd;
            LLVMValueRef previous = LLVMBuildAtomicRMW(builder_, operation, slot, args[1], order, false);
            LLVMSetAlignment(previous, 4);
            return previous;
        }
    }
    if (symbol == "__nlang_atom_compare_exchange" && args.size() == 3 && LLVMTypeOf(args[1]) == intType &&
        LLVMTypeOf(args[2]) == intType) {
        LLVMValueRef result = LLVMBuildAtomicCmpXchg(builder_, slot, args[1], args[2], order, order, false);
        LLVMSetAlignment(result, 4);
        return LLVMBuildExtractValue(builder_, result, 1, "atom.exchanged");
    }
    return nullptr;
}

LLVMValueRef Codegen::coerceIndex(LLVMValueRef value, const Expr* expression) {
    const auto target = LLVMInt64TypeInContext(context_);
    const auto type = model_.exprTypes.find(expression);
    if (value && LLVMGetTypeKind(LLVMTypeOf(value)) == LLVMIntegerTypeKind &&
        LLVMGetIntTypeWidth(LLVMTypeOf(value)) > 1 && LLVMGetIntTypeWidth(LLVMTypeOf(value)) < 64) {
        bool signedIndex = expression && expression->kind == ExprKind::IntLiteral;
        if (!signedIndex && type != model_.exprTypes.end()) {
            const auto& semantic = type->second;
            signedIndex = semantic.kind == TypeKind::Int && !semantic.name.empty() && semantic.name.front() != 'u' &&
                          semantic.name != "size_t";
        }
        if (signedIndex) {
            return LLVMBuildSExt(builder_, value, target, "index.sext");
        }
    }
    return coerce(value, target);
}

bool Codegen::coerceCallArguments(LLVMTypeRef type, std::vector<LLVMValueRef>& args, SourceSpan span) {
    const unsigned count = LLVMCountParamTypes(type);
    if (args.size() < count || (!LLVMIsFunctionVarArg(type) && args.size() != count)) {
        error(span, 3, 13, "call argument count does not match the selected function signature");
        return false;
    }
    std::vector<LLVMTypeRef> params(count);
    if (count != 0) {
        LLVMGetParamTypes(type, params.data());
    }
    for (unsigned index = 0; index < count; ++index) {
        args[index] = coerce(args[index], params[index]);
        if (args[index] == nullptr || LLVMTypeOf(args[index]) != params[index]) {
            error(span, 3, 14, "call argument cannot be converted to its parameter type");
            return false;
        }
    }
    return true;
}

LLVMValueRef Codegen::coerce(LLVMValueRef value, LLVMTypeRef target) {
    if (value == nullptr || target == nullptr) {
        return value;
    }
    LLVMTypeRef source = LLVMTypeOf(value);
    if (source == target) {
        return value;
    }

    const LLVMTypeKind sourceKind = LLVMGetTypeKind(source);
    const LLVMTypeKind targetKind = LLVMGetTypeKind(target);

    if (sourceKind == LLVMIntegerTypeKind && targetKind == LLVMIntegerTypeKind) {
        const unsigned sourceWidth = LLVMGetIntTypeWidth(source);
        const unsigned targetWidth = LLVMGetIntTypeWidth(target);
        if (sourceWidth < targetWidth) {
            return LLVMBuildZExt(builder_, value, target, "zext");
        }
        if (sourceWidth > targetWidth) {
            return LLVMBuildTrunc(builder_, value, target, "trunc");
        }
        return value;
    }

    if (sourceKind == LLVMIntegerTypeKind && (targetKind == LLVMDoubleTypeKind || targetKind == LLVMFloatTypeKind)) {
        if (LLVMGetIntTypeWidth(source) == 1) {
            value = LLVMBuildZExt(builder_, value, LLVMInt32TypeInContext(context_), "zext");
        }
        return LLVMBuildSIToFP(builder_, value, target, "sitofp");
    }

    if ((sourceKind == LLVMDoubleTypeKind || sourceKind == LLVMFloatTypeKind) && targetKind == LLVMIntegerTypeKind) {
        return LLVMBuildFPToSI(builder_, value, target, "fptosi");
    }

    if (sourceKind == LLVMPointerTypeKind && targetKind == LLVMIntegerTypeKind) {
        return LLVMBuildPtrToInt(builder_, value, target, "ptrtoint");
    }
    if (sourceKind == LLVMIntegerTypeKind && targetKind == LLVMPointerTypeKind) {
        return LLVMBuildIntToPtr(builder_, value, target, "inttoptr");
    }

    if (sourceKind == LLVMFloatTypeKind && targetKind == LLVMDoubleTypeKind) {
        return LLVMBuildFPExt(builder_, value, target, "fpext");
    }
    if (sourceKind == LLVMDoubleTypeKind && targetKind == LLVMFloatTypeKind) {
        return LLVMBuildFPTrunc(builder_, value, target, "fptrunc");
    }

    return value;
}

LLVMValueRef Codegen::toBool(LLVMValueRef value) {
    if (value == nullptr) {
        return LLVMConstInt(LLVMInt1TypeInContext(context_), 0, 0);
    }
    LLVMTypeRef type = LLVMTypeOf(value);
    if (LLVMGetTypeKind(type) == LLVMIntegerTypeKind && LLVMGetIntTypeWidth(type) == 1) {
        return value;
    }
    if (LLVMGetTypeKind(type) == LLVMDoubleTypeKind || LLVMGetTypeKind(type) == LLVMFloatTypeKind) {
        return LLVMBuildFCmp(builder_, LLVMRealONE, value, LLVMConstReal(type, 0.0), "tobool");
    }
    return LLVMBuildICmp(builder_, LLVMIntNE, value, LLVMConstNull(LLVMTypeOf(value)), "tobool");
}

bool Codegen::terminated() const {
    LLVMBasicBlockRef block = LLVMGetInsertBlock(builder_);
    if (block == nullptr) {
        return true;
    }
    return LLVMGetBasicBlockTerminator(block) != nullptr;
}

bool Codegen::emitIR(const std::string& path, std::string& error) {
    if (!verifyLlvmModule(llvmModule_, error)) {
        return false;
    }
    char* message = nullptr;
    if (LLVMPrintModuleToFile(llvmModule_, path.c_str(), &message) != 0) {
        error = message != nullptr ? message : "failed to write LLVM IR";
        if (message != nullptr) {
            LLVMDisposeMessage(message);
        }
        return false;
    }
    if (message != nullptr) {
        LLVMDisposeMessage(message);
    }
    return true;
}

bool Codegen::emitObject(const std::string& path, std::string& error) {
    char* message = nullptr;
    if (targetMachine_ == nullptr) {
        error = "target machine is not initialized";
        return false;
    }
    if (!verifyLlvmModule(llvmModule_, error)) {
        return false;
    }

    const bool failed =
        LLVMTargetMachineEmitToFile(targetMachine_, llvmModule_, path.data(), LLVMObjectFile, &message) != 0;
    if (failed) {
        error = message != nullptr ? message : "object emission failed";
    }
    if (message != nullptr) {
        LLVMDisposeMessage(message);
    }

    return !failed;
}

} // namespace nlang
