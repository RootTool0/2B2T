// --==:: N Language. ::==--
// Module: N -> Compiler -> Core -> Loader

#include "nlang/loader/loader.h"

#include "ast_clone.h"
#include "nlang/common/literal.h"
#include "nlang/lexer/lexer.h"
#include "nlang/parser/parser.h"
#include "nlang/plugin/plugin.h"

#include <algorithm>
#include <fstream>
#include <iterator>
#include <map>
#include <optional>
#include <sstream>
#include <string_view>
#include <system_error>
#include <unordered_map>
#include <unordered_set>
#include <utility>

#ifdef _WIN32
#include <windows.h>
#endif

namespace nlang {

std::filesystem::path utf8Path(const std::string& text) {
#ifdef _WIN32
    if (text.empty()) {
        return {};
    }
    const int length = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    if (length <= 0) {
        return std::filesystem::path(text);
    }
    std::wstring wide(static_cast<std::size_t>(length), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), wide.data(), length);
    return std::filesystem::path(wide);
#else
    return std::filesystem::path(text);
#endif
}

namespace {

std::string literalText(const Expr& expr) {
    return decodeString(expr.text);
}

std::string qualifiedName(const std::vector<std::string>& parts) {
    std::string name;
    for (const auto& part : parts) {
        if (!name.empty()) {
            name += "::";
        }
        name += part;
    }
    return name;
}

std::string pathText(const std::filesystem::path& file) {
    const auto text = file.u8string();
    return {text.begin(), text.end()};
}

std::string pathKey(const std::filesystem::path& file) {
    std::error_code error;
    const auto canonical = std::filesystem::weakly_canonical(file, error);
    return pathText(error ? file : canonical);
}

bool isNamespace(const std::string& name) {
    const auto isIdentifierStart = [](unsigned char c) {
        return c == '_' || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c >= 0x80;
    };
    return !name.empty() && keywordKind(name) == TokenKind::Invalid && isIdentifierStart(name.front()) &&
           std::all_of(name.begin() + 1, name.end(), [&](char c) {
               return isIdentifierStart(c) || (c >= '0' && c <= '9');
           });
}

bool startsNamespace(const std::string& name, const std::string& prefix) {
    return name.starts_with(prefix) && name.compare(prefix.size(), 2, "::") == 0;
}

struct Binding {
    std::string name;
    std::string origin;
};

using Bindings = std::map<std::string, Binding>;
using Names = std::unordered_set<std::string>;

struct ModuleScope {
    struct Import {
        const ModuleScope* module;
        bool named;
    };

    std::string origin;
    std::string prefix;
    std::string exportName;
    Module declarations;
    Bindings names;
    Bindings exports;
    Names namespaces;
    Names importNamespaces;
    Names unavailable;
    std::map<std::pair<std::string, std::string>, Import> imports;
    std::map<const Decl*, std::string> scopes;
    bool loading = false;
    bool ready = false;
};

class IncludeLoader {
public:
    IncludeLoader(SourceManager& sources, Diagnostics& diagnostics, const LoaderOptions& options)
        : sources_(sources), diagnostics_(diagnostics), options_(options) {}

    bool run(Module& module, const std::filesystem::path& sourceDir) {
        addRoot(sourceDir);
        std::error_code cwdError;
        const auto cwd = std::filesystem::current_path(cwdError);
        if (!cwdError) {
            addRoot(cwd);
        }
        for (const auto& dir : options_.searchDirs) {
            addRoot(dir);
        }
        for (const auto& dir : options_.preloadDirs) {
            addRoot(dir);
            std::error_code ec;
            if (!std::filesystem::is_directory(dir, ec)) {
                continue;
            }
            std::vector<std::filesystem::path> files;
            for (std::filesystem::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
                const auto& entry = *it;
                if (entry.is_regular_file(ec) && entry.path().extension() == ".n") {
                    files.push_back(entry.path());
                }
            }
            if (ec) {
                diagnostics_.error(Stage::Driver, 3, 3, "cannot read preload directory: " + ec.message());
                return false;
            }
            std::sort(files.begin(), files.end());
            for (const auto& file : files) {
                if (ModuleScope* library = loadFile(file, {}, {}, true)) {
                    bindModule(root_, *library, {}, {}, {}, false);
                }
            }
        }
        if (!module.decls.empty() && sources_.has(module.decls.front()->span.source)) {
            root_.origin = pathKey(utf8Path(sources_.file(module.decls.front()->span.source).path));
        }
        prepare(root_, std::move(module), sourceDir);
        std::unordered_set<const ModuleScope*> active;
        collectImports(root_, active);
        for (auto* dependency : loadedOrder_) {
            if (!active.contains(dependency)) {
                continue;
            }
            for (auto& decl : dependency->declarations.decls) {
                module.decls.push_back(std::move(decl));
            }
        }
        for (auto& decl : root_.declarations.decls) {
            module.decls.push_back(std::move(decl));
        }
        specializeTemplates(module);
        return !diagnostics_.hasErrors();
    }

private:
    using TypeArguments = std::map<std::string, const TypeNode*>;

    static std::string typeSpelling(const TypeNode& type) {
        switch (type.kind) {
        case AstTypeKind::Named: {
            std::string result = qualifiedName(type.name);
            if (!type.typeArgs.empty()) {
                result += "<";
                for (std::size_t i = 0; i < type.typeArgs.size(); ++i) {
                    if (i != 0) {
                        result += ",";
                    }
                    if (type.typeArgs[i]) {
                        result += typeSpelling(*type.typeArgs[i]);
                    }
                }
                result += ">";
            }
            return result;
        }
        case AstTypeKind::Pointer:
            return (type.element ? typeSpelling(*type.element) : "auto") + "*";
        case AstTypeKind::Reference:
            return (type.element ? typeSpelling(*type.element) : "auto") + "&";
        case AstTypeKind::Array:
            return (type.element ? typeSpelling(*type.element) : "auto") + "[" +
                   (type.size ? type.size->text : std::string{}) + "]";
        case AstTypeKind::Slice:
            return (type.element ? typeSpelling(*type.element) : "auto") + "[]";
        case AstTypeKind::Bracket:
            return "[" + (type.element ? typeSpelling(*type.element) : "auto") + "]";
        case AstTypeKind::Union: {
            std::string result = "{";
            for (std::size_t i = 0; i < type.fields.size(); ++i) {
                if (i != 0) {
                    result += "|";
                }
                result += type.fields[i].first + ":" +
                          (type.fields[i].second ? typeSpelling(*type.fields[i].second) : "auto");
            }
            return result + "}";
        }
        }
        return "auto";
    }

    static std::string encodeType(std::string_view text) {
        static constexpr char digits[] = "0123456789abcdef";
        std::string result;
        for (const unsigned char value : text) {
            if ((value >= 'a' && value <= 'z') || (value >= 'A' && value <= 'Z') || (value >= '0' && value <= '9')) {
                result.push_back(static_cast<char>(value));
            } else {
                result.push_back('_');
                result.push_back(digits[value >> 4]);
                result.push_back(digits[value & 0x0f]);
            }
        }
        return result;
    }

    static std::string specializationName(const Decl& declaration, const std::vector<const TypeNode*>& arguments) {
        std::string name = declaration.name + "__template";
        for (const auto* argument : arguments) {
            name += "_";
            name += encodeType(argument ? typeSpelling(*argument) : "auto");
        }
        return name;
    }

    static void substituteType(TypePtr& type, const TypeArguments& arguments);
    static void substituteExpr(ExprPtr& expr, const TypeArguments& arguments);
    static void substituteStmt(Stmt& stmt, const TypeArguments& arguments);
    static void substituteDecl(Decl& decl, const TypeArguments& arguments);

    void specializeTemplates(Module& module) {
        std::vector<DeclPtr> declarations;
        declarations.reserve(module.decls.size());
        for (auto& declaration : module.decls) {
            if (declaration->templateParams.empty()) {
                declarations.push_back(std::move(declaration));
            } else {
                const std::string name = declaration->name;
                const bool inserted = templates_.try_emplace(name, std::move(declaration)).second;
                if (!inserted) {
                    diagnostics_.error(Stage::Driver, 4, 2, "duplicate template '" + name + "'", declaration->span);
                }
            }
        }
        module.decls = std::move(declarations);

        for (auto& declaration : module.decls) {
            resolveDecl(*declaration);
        }
        for (std::size_t index = 0; index < pendingSpecializations_.size(); ++index) {
            resolveDecl(*pendingSpecializations_[index]);
        }
        for (auto& declaration : pendingSpecializations_) {
            module.decls.push_back(std::move(declaration));
        }
        pendingSpecializations_.clear();
    }

    const Decl* findTemplate(std::string_view name) const {
        const auto found = templates_.find(std::string(name));
        return found == templates_.end() ? nullptr : found->second.get();
    }

    std::string instantiateTemplate(const Decl& declaration, const std::vector<const TypeNode*>& arguments,
                                    SourceSpan span) {
        if (arguments.size() != declaration.templateParams.size()) {
            diagnostics_.error(Stage::Driver, 4, 2,
                               "template '" + declaration.name + "' expects " +
                                   std::to_string(declaration.templateParams.size()) + " type argument(s), got " +
                                   std::to_string(arguments.size()),
                               span);
            return declaration.name;
        }
        std::vector<TypePtr> resolvedArguments;
        resolvedArguments.reserve(arguments.size());
        for (const auto* argument : arguments) {
            resolvedArguments.push_back(argument ? template_detail::clone(*argument) : nullptr);
            if (resolvedArguments.back()) {
                resolveType(resolvedArguments.back());
            }
        }
        std::vector<const TypeNode*> resolved;
        resolved.reserve(resolvedArguments.size());
        for (const auto& argument : resolvedArguments) {
            resolved.push_back(argument.get());
        }
        const std::string name = specializationName(declaration, resolved);
        if (name.size() > 4096) {
            diagnostics_.error(Stage::Driver, 4, 1, "generic specialization name exceeds 4096 bytes", span);
            return declaration.name;
        }
        if (specializationNames_.contains(name)) {
            return name;
        }
        if (pendingSpecializations_.size() >= kMaxSpecializations) {
            if (!specializationLimitReported_) {
                diagnostics_.error(Stage::Driver, 4, 1, "generic specialization limit exceeded", span);
                specializationLimitReported_ = true;
            }
            return name;
        }

        TypeArguments substitutions;
        for (std::size_t i = 0; i < resolvedArguments.size(); ++i) {
            substitutions.emplace(declaration.templateParams[i], resolvedArguments[i].get());
        }
        auto specialization = template_detail::clone(declaration);
        specialization->name = name;
        specialization->templateParams.clear();
        substituteDecl(*specialization, substitutions);
        specializationNames_.insert(name);
        pendingSpecializations_.push_back(std::move(specialization));
        return name;
    }

    void resolveType(TypePtr& type) {
        if (!type) {
            return;
        }
        for (auto& argument : type->typeArgs) {
            resolveType(argument);
        }
        resolveType(type->element);
        resolveExpr(type->size);
        for (auto& field : type->fields) {
            resolveType(field.second);
        }

        if (type->kind != AstTypeKind::Named) {
            return;
        }
        const std::string name = qualifiedName(type->name);
        const Decl* declaration = findTemplate(name);
        if (type->typeArgs.empty()) {
            if (declaration && declaration->kind != DeclKind::Function) {
                diagnostics_.error(Stage::Driver, 4, 2, "type template '" + name + "' requires type arguments",
                                   type->span);
            }
            return;
        }
        if (!declaration || (declaration->kind != DeclKind::Class && declaration->kind != DeclKind::Object &&
                             declaration->kind != DeclKind::Form)) {
            diagnostics_.error(Stage::Driver, 4, 3, "no type template named '" + name + "'", type->span);
            type->typeArgs.clear();
            return;
        }
        std::vector<const TypeNode*> arguments;
        for (const auto& argument : type->typeArgs) {
            arguments.push_back(argument.get());
        }
        type->name = {instantiateTemplate(*declaration, arguments, type->span)};
        type->typeArgs.clear();
    }

    void resolveExpr(ExprPtr& expression) {
        if (!expression) {
            return;
        }
        for (auto& argument : expression->typeArgs) {
            resolveType(argument);
        }
        if (expression->targetType) {
            resolveType(expression->targetType);
        }
        for (auto& argument : expression->args) {
            resolveExpr(argument);
        }
        for (auto& decorator : expression->decorators) {
            for (auto& argument : decorator.args) {
                resolveExpr(argument);
            }
        }
        resolveExpr(expression->lhs);
        resolveExpr(expression->rhs);
        resolveExpr(expression->third);
        for (auto& statement : expression->stmts) {
            resolveStmt(*statement);
        }

        if (expression->kind != ExprKind::Name || expression->typeArgs.empty()) {
            return;
        }
        const std::string name = qualifiedName(expression->path);
        const Decl* declaration = findTemplate(name);
        if (!declaration || (declaration->kind != DeclKind::Function && declaration->kind != DeclKind::Class &&
                             declaration->kind != DeclKind::Object && declaration->kind != DeclKind::Form)) {
            diagnostics_.error(Stage::Driver, 4, 3, "no callable template named '" + name + "'", expression->span);
            expression->typeArgs.clear();
            return;
        }
        std::vector<const TypeNode*> arguments;
        for (const auto& argument : expression->typeArgs) {
            arguments.push_back(argument.get());
        }
        const std::string specialization = instantiateTemplate(*declaration, arguments, expression->span);
        expression->path = {specialization};
        expression->text = specialization;
        expression->typeArgs.clear();
    }

    void resolveStmt(Stmt& statement) {
        resolveExpr(statement.expr);
        resolveExpr(statement.cond);
        resolveExpr(statement.step);
        resolveExpr(statement.rangeStart);
        resolveExpr(statement.rangeEnd);
        if (statement.decl) {
            resolveDecl(*statement.decl);
        }
        if (statement.init) {
            resolveStmt(*statement.init);
        }
        for (auto& child : statement.body) {
            resolveStmt(*child);
        }
        for (auto& child : statement.elseBody) {
            resolveStmt(*child);
        }
        for (auto& arm : statement.matchArms) {
            resolveExpr(arm.cond);
            for (auto& child : arm.body) {
                resolveStmt(*child);
            }
        }
    }

    void resolveDecl(Decl& declaration) {
        resolveType(declaration.type);
        resolveExpr(declaration.typeExpression);
        resolveExpr(declaration.init);
        resolveExpr(declaration.value);
        for (auto& item : declaration.vars) {
            resolveType(item.type);
            resolveExpr(item.init);
        }
        for (auto& variant : declaration.variants) {
            for (auto& parameter : variant.params) {
                resolveType(parameter.type);
                resolveExpr(parameter.defaultValue);
                resolveExpr(parameter.count);
            }
            if (variant.ret) {
                for (auto& type : variant.ret->types) {
                    resolveType(type);
                }
                for (auto& named : variant.ret->named) {
                    resolveType(named.type);
                }
            }
            resolveExpr(variant.contractCond);
            for (auto& statement : variant.body) {
                resolveStmt(*statement);
            }
            for (auto& statement : variant.defaultBody) {
                resolveStmt(*statement);
            }
        }
        for (auto& member : declaration.members) {
            resolveDecl(*member);
        }
        for (auto& statement : declaration.stmts) {
            resolveStmt(*statement);
        }
    }

    static constexpr std::size_t kMaxSpecializations = 256;
    std::map<std::string, DeclPtr> templates_;
    Names specializationNames_;
    std::vector<DeclPtr> pendingSpecializations_;
    bool specializationLimitReported_ = false;

    static void collectImports(const ModuleScope& scope, std::unordered_set<const ModuleScope*>& active) {
        for (const auto& [key, dependency] : scope.imports) {
            if (active.insert(dependency.module).second) {
                collectImports(*dependency.module, active);
            }
        }
    }

    ModuleScope* loadFile(const std::filesystem::path& file, const std::string& requested, SourceSpan span,
                          bool preload = false) {
        if (diagnostics_.hasErrors()) {
            return nullptr;
        }
        std::error_code ec;
        const auto canonical = std::filesystem::canonical(file, ec);
        if (ec || !permitted(canonical)) {
            diagnostics_.error(Stage::Driver, 3, 10, "module outside import roots; add its directory with -I", span);
            return nullptr;
        }
        const std::string key = pathText(canonical);
        auto& scope = loaded_[key];
        if (scope.loading || (!root_.origin.empty() && root_.origin == key)) {
            diagnostics_.error(Stage::Driver, 3, 9, "circular @add of '" + pathText(file) + "'", span);
            return nullptr;
        }
        if (scope.ready) {
            return &scope;
        }

        std::string error;
        if (importDepth_ >= 128) {
            diagnostics_.error(Stage::Driver, 3, 11, "import nesting exceeds 128 files", span);
            return nullptr;
        }
        const auto loadedId = sources_.loadPath(canonical, error);
        if (!loadedId) {
            diagnostics_.error(Stage::Driver, 3, 3,
                               "cannot read '" + (requested.empty() ? pathText(file) : requested) + "': " + error,
                               span);
            return nullptr;
        }
        const auto id = options_.plugins ? options_.plugins->expand(sources_, *loadedId, diagnostics_) : *loadedId;
        if (diagnostics_.hasErrors()) {
            return nullptr;
        }
        Lexer lexer(sources_, id, diagnostics_);
        Parser parser(sources_, id, lexer.tokenize(), diagnostics_);
        Module parsed = parser.parseModule();
        if (diagnostics_.hasErrors()) {
            return nullptr;
        }

        scope.origin = key;
        if (!preload) {
            scope.prefix = "$module" + std::to_string(moduleCounter_++) + "$";
        }
        scope.loading = true;
        ++importDepth_;
        prepare(scope, std::move(parsed), file.parent_path());
        --importDepth_;
        scope.loading = false;
        scope.ready = true;
        loadedOrder_.push_back(&scope);
        return &scope;
    }

    void prepare(ModuleScope& scope, Module module, const std::filesystem::path& baseDir) {
        DeclPtr exportDecl;
        for (auto& decl : module.decls) {
            if (decl->kind == DeclKind::CompilerCall && decl->name == "export") {
                if (exportDecl) {
                    diagnostics_.error(Stage::Driver, 3, 5, "a file may contain only one @export block", decl->span);
                } else {
                    exportDecl = std::move(decl);
                }
                continue;
            }
            processDecl(scope, std::move(decl), {}, baseDir);
        }
        collectExports(scope, exportDecl.get());
        Names exported;
        for (const auto& [key, binding] : scope.exports) {
            exported.insert(binding.name);
        }
        for (const auto& decl : scope.declarations.decls) {
            rewriteDecl(scope, *decl, scope.scopes.at(decl.get()), {});
            if (scope.prefix.empty()) {
                continue;
            }
            decl->modulePrivate = !exported.contains(decl->name);
            for (auto& member : decl->members) {
                member->modulePrivate =
                    decl->kind == DeclKind::Extern ? !exported.contains(member->name) : decl->modulePrivate;
            }
        }
    }

    void collectExports(ModuleScope& scope, const Decl* decl) {
        if (!decl) {
            for (const auto& entry : scope.names) {
                if (entry.first.find("$scope") == std::string::npos) {
                    scope.exports.insert(entry);
                }
            }
            return;
        }
        if (decl->critical || decl->value || decl->args.size() > 1 ||
            (!decl->args.empty() &&
             (decl->args.front()->kind != ExprKind::StringLiteral || !isNamespace(literalText(*decl->args.front()))))) {
            diagnostics_.error(Stage::Driver, 3, 5, "@export expects an optional namespace name string", decl->span);
            return;
        }
        if (!decl->args.empty()) {
            scope.exportName = literalText(*decl->args.front());
        }
        for (const auto& stmt : decl->stmts) {
            if (stmt->kind == StmtKind::Empty) {
                continue;
            }
            const Expr* name = stmt->kind == StmtKind::Expr ? stmt->expr.get() : nullptr;
            if (name && name->kind == ExprKind::Call && name->args.empty()) {
                name = name->lhs.get();
            }
            if (!name || name->kind != ExprKind::Name || name->path.empty()) {
                diagnostics_.error(Stage::Driver, 3, 6, "@export entries must be declaration or namespace names",
                                   stmt->span);
                continue;
            }
            const std::string key = qualifiedName(name->path);
            const auto exact = scope.names.find(key);
            if (exact != scope.names.end()) {
                scope.exports.insert(*exact);
            }
            auto entry = scope.names.lower_bound(key + "::");
            if (exact == scope.names.end() && (entry == scope.names.end() || !startsNamespace(entry->first, key))) {
                if (!scope.namespaces.contains(key) && !scope.importNamespaces.contains(key)) {
                    diagnostics_.error(Stage::Driver, 3, 6, "unknown @export name '" + key + "'", name->span);
                }
                continue;
            }
            while (entry != scope.names.end() && startsNamespace(entry->first, key)) {
                scope.exports.insert(*entry++);
            }
        }
        for (const auto& entry : scope.names) {
            if (!scope.exports.contains(entry.first)) {
                scope.unavailable.insert(entry.first);
            }
        }
    }

    bool selected(const Decl& decl) {
        for (const auto& decorator : decl.decorators) {
            if (decorator.name != "target") {
                continue;
            }
            bool matchesTarget = false;
            if (decorator.args.empty()) {
                diagnostics_.error(Stage::Driver, 3, 4, "$target requires a platform name", decorator.span);
                return false;
            }
            for (const auto& argument : decorator.args) {
                const std::string platform = literalText(*argument);
                if (argument->kind != ExprKind::StringLiteral || (platform != "windows" && platform != "linux")) {
                    diagnostics_.error(Stage::Driver, 3, 4, R"($target expects "windows" or "linux")", decorator.span);
                    return false;
                }
                matchesTarget = matchesTarget || platform == options_.targetPlatform;
            }
            if (!matchesTarget) {
                return false;
            }
        }
        return true;
    }

    void processDecl(ModuleScope& scope, DeclPtr decl, const std::string& current,
                     const std::filesystem::path& baseDir) {
        if (!selected(*decl)) {
            return;
        }
        if (decl->kind == DeclKind::CompilerCall) {
            if (decl->name == "add") {
                import(scope, decl->args, decl->span, current, {}, baseDir, decl->critical);
                return;
            }
            if (decl->name == "def" && !decl->args.empty()) {
                processDefinition(scope, std::move(decl), current, baseDir);
                return;
            }
            if (decl->name == "del" && !decl->args.empty()) {
                eraseBinding(scope, *decl->args.front(), current, baseDir);
                return;
            }
            if (decl->name == "preset" || decl->name == "use") {
                return;
            }
            if (decl->name == "export") {
                diagnostics_.error(Stage::Driver, 3, 5, "@export belongs at file scope", decl->span);
                return;
            }
        }

        decl->origin = scope.origin;
        if (decl->kind == DeclKind::Namespace) {
            const auto name = current + decl->name;
            scope.namespaces.insert(name);
            for (auto& member : decl->members) {
                processDecl(scope, std::move(member), name + "::", baseDir);
            }
            return;
        }
        if (decl->kind == DeclKind::Function || decl->kind == DeclKind::Oper || decl->kind == DeclKind::Class ||
            decl->kind == DeclKind::Object || decl->kind == DeclKind::Form) {
            if (!decl->name.empty()) {
                bindName(scope, decl->name, current, decl->span);
            }
        }
        if (decl->kind == DeclKind::Extern) {
            std::erase_if(decl->members, [&](const DeclPtr& member) {
                return !selected(*member);
            });
            for (auto& member : decl->members) {
                if (member->kind != DeclKind::Function && member->kind != DeclKind::Oper) {
                    continue;
                }
                member->externalName = member->name;
                bindName(scope, member->name, current, member->span);
            }
        }
        if (decl->kind == DeclKind::Var || decl->kind == DeclKind::VarBlock) {
            std::erase_if(decl->vars, [&](VarItem& item) {
                if (item.init && item.init->kind == ExprKind::CompilerCall && item.init->text == "add") {
                    for (const auto& alias : item.names) {
                        import(scope, item.init->args, item.init->span, current, alias, baseDir, item.init->flag);
                    }
                    return true;
                }
                for (auto& name : item.names) {
                    bindName(scope, name, current, item.span);
                }
                return false;
            });
            if (decl->vars.empty()) {
                return;
            }
        }
        scope.scopes.emplace(decl.get(), current);
        scope.declarations.decls.push_back(std::move(decl));
    }

    void bindName(ModuleScope& scope, std::string& name, const std::string& current, SourceSpan span) {
        const auto sourceName = current + name;
        name = scope.prefix + sourceName;
        insertBinding(scope, sourceName, Binding{name, scope.origin}, span);
    }

    void insertBinding(ModuleScope& scope, const std::string& name, const Binding& binding, SourceSpan span) {
        const auto [entry, inserted] = scope.names.try_emplace(name, binding);
        if (!inserted && entry->second.name != binding.name) {
            diagnostics_.error(Stage::Driver, 3, 8, "conflicting module binding for '" + name + "'", span);
        }
    }

    void import(ModuleScope& scope, const std::vector<ExprPtr>& args, SourceSpan span, const std::string& current,
                const std::string& alias, const std::filesystem::path& baseDir, bool replace) {
        if (args.size() != 1 || args.front()->kind != ExprKind::StringLiteral) {
            diagnostics_.error(Stage::Driver, 3, 1, "@add expects a string literal path", span);
            return;
        }
        const std::string requested = literalText(*args.front());
        if (requested.empty() || requested.find('\0') != std::string::npos) {
            diagnostics_.error(Stage::Driver, 3, 1, "@add needs a nonempty path without NUL", span);
            return;
        }
        std::filesystem::path file;
        if (!resolve(requested, baseDir, file)) {
            diagnostics_.error(Stage::Driver, 3, 2, "cannot find @add file '" + requested + "'", span);
            return;
        }
        if (ModuleScope* dependency = loadFile(file, requested, span)) {
            bindModule(scope, *dependency, current, alias, span, replace);
        }
    }

    void bindModule(ModuleScope& importer, const ModuleScope& dependency, const std::string& current,
                    const std::string& alias, SourceSpan span, bool replace) {
        const auto& name = alias.empty() ? dependency.exportName : alias;
        const auto prefix = name.empty() ? current : current + name + "::";
        if (!name.empty()) {
            for (auto other = importer.imports.lower_bound({prefix, {}});
                 other != importer.imports.end() && other->first.first == prefix; ++other) {
                if (other->second.named && other->first.second != dependency.origin) {
                    diagnostics_.error(Stage::Driver, 3, 8, "conflicting module binding for '" + current + name + "'",
                                       span);
                    return;
                }
            }
        }
        const auto [entry, inserted] = importer.imports.try_emplace(std::pair{prefix, dependency.origin},
                                                                    ModuleScope::Import{&dependency, !name.empty()});
        if (!inserted && !name.empty()) {
            entry->second.named = true;
        }
        if (replace) {
            std::erase_if(importer.names, [&](const auto& entry) {
                return entry.first.starts_with(prefix) && entry.second.origin == dependency.origin;
            });
        }
        for (const auto& [key, binding] : dependency.exports) {
            insertBinding(importer, prefix + key, Binding{binding.name, dependency.origin}, span);
        }
        addImportMetadata(importer, dependency, prefix, !name.empty());
    }

    static void addImportMetadata(ModuleScope& importer, const ModuleScope& dependency, const std::string& prefix,
                                  bool named) {
        if (named) {
            importer.importNamespaces.insert(prefix.substr(0, prefix.size() - 2));
        }
        for (const auto& [key, binding] : dependency.exports) {
            for (auto separator = key.find("::"); separator != std::string::npos;
                 separator = key.find("::", separator + 2)) {
                importer.importNamespaces.insert(prefix + key.substr(0, separator));
            }
        }
        for (const auto& key : dependency.unavailable) {
            importer.unavailable.insert(prefix + key);
        }
    }

    static void rebuildImportMetadata(ModuleScope& scope) {
        scope.importNamespaces.clear();
        scope.unavailable.clear();
        for (const auto& [key, dependency] : scope.imports) {
            addImportMetadata(scope, *dependency.module, key.first, dependency.named);
        }
    }

    void eraseBinding(ModuleScope& scope, const Expr& target, const std::string& current,
                      const std::filesystem::path& baseDir) {
        const auto key = target.kind == ExprKind::StringLiteral ? literalText(target) : qualifiedName(target.path);
        std::filesystem::path file;
        if (target.kind == ExprKind::StringLiteral && resolve(key, baseDir, file)) {
            const auto origin = pathKey(file);
            std::erase_if(scope.names, [&](const auto& entry) {
                return entry.second.origin == origin;
            });
            std::erase_if(scope.imports, [&](const auto& entry) {
                return entry.first.second == origin;
            });
            rebuildImportMetadata(scope);
            return;
        }
        const auto name = current + key;
        if (&scope == &root_) {
            const auto binding = scope.names.find(name);
            if (binding != scope.names.end() && binding->second.name == name &&
                binding->second.origin != root_.origin) {
                const auto library = loaded_.find(binding->second.origin);
                if (library != loaded_.end()) {
                    eraseVariable(library->second, name);
                }
            }
        }
        scope.names.erase(name);
        if (scope.importNamespaces.contains(name)) {
            std::erase_if(scope.names, [&](const auto& entry) {
                return startsNamespace(entry.first, name);
            });
            std::erase_if(scope.imports, [&](const auto& entry) {
                return startsNamespace(entry.first.first, name);
            });
            rebuildImportMetadata(scope);
        }
        eraseVariable(scope, scope.prefix + name);
    }

    static void eraseVariable(ModuleScope& scope, const std::string& name) {
        std::erase_if(scope.declarations.decls, [&](const auto& decl) {
            if (decl->kind != DeclKind::Var && decl->kind != DeclKind::VarBlock) {
                return false;
            }
            for (auto& item : decl->vars) {
                std::erase(item.names, name);
            }
            std::erase_if(decl->vars, [](const VarItem& item) {
                return item.names.empty();
            });
            if (!decl->vars.empty()) {
                return false;
            }
            scope.scopes.erase(decl.get());
            return true;
        });
    }

    void processDefinition(ModuleScope& scope, DeclPtr decl, const std::string& current,
                           const std::filesystem::path& baseDir) {
        const Expr& arg = *decl->args.front();
        const std::string key = arg.kind == ExprKind::StringLiteral ? literalText(arg) : arg.text;
        if (decl->critical) {
            eraseBinding(scope, arg, current, baseDir);
        }
        auto var = std::make_unique<Decl>();
        var->kind = DeclKind::Var;
        var->span = decl->span;
        var->attributes.push_back("const");
        auto& item = var->vars.emplace_back();
        item.span = decl->span;
        item.names.push_back(key);
        item.type = std::move(decl->type);
        item.init = std::move(decl->value);
        if (decl->members.empty()) {
            processDecl(scope, std::move(var), current, baseDir);
            return;
        }

        const auto scopeName = "$scope" + std::to_string(scopedDefCounter_++) + "::";
        processDecl(scope, std::move(var), current + scopeName, baseDir);
        for (auto& member : decl->members) {
            const auto oldSize = scope.declarations.decls.size();
            processDecl(scope, std::move(member), current, baseDir);
            for (std::size_t i = oldSize; i < scope.declarations.decls.size(); ++i) {
                scope.scopes.at(scope.declarations.decls[i].get()) += scopeName;
            }
        }
    }

    const Binding* findBinding(const ModuleScope& scope, std::string current, const std::string& name, SourceSpan span,
                               bool report, bool memberAccess = false) {
        for (;;) {
            const auto key = current + name;
            if (auto entry = scope.names.find(key); entry != scope.names.end()) {
                return &entry->second;
            }
            if (auto entry = root_.names.find(key); entry != root_.names.end() &&
                                                    !entry->second.name.starts_with("$module") &&
                                                    entry->second.origin != root_.origin) {
                return &entry->second;
            }
            if (report && scope.unavailable.contains(key)) {
                diagnostics_.error(Stage::Driver, 3, 7, "'" + name + "' is not exported", span);
                return nullptr;
            }
            const auto qualifier = name.find("::");
            if (report && qualifier != std::string::npos &&
                scope.importNamespaces.contains(current + name.substr(0, qualifier)) &&
                !scope.namespaces.contains(key) && !scope.importNamespaces.contains(key) &&
                (!memberAccess || scope.importNamespaces.contains(key.substr(0, key.rfind("::"))))) {
                diagnostics_.error(Stage::Driver, 3, 7, "unknown module member '" + name + "'", span);
                return nullptr;
            }
            if (current.empty()) {
                return nullptr;
            }
            const auto parent = current.rfind("::", current.size() - 3);
            current.resize(parent == std::string::npos ? 0 : parent + 2);
        }
    }

    bool rewritePath(const ModuleScope& scope, const std::string& current, const Names& locals,
                     std::vector<std::string>& path, SourceSpan span, bool report = true) {
        if (path.empty() || locals.contains(path.front())) {
            return false;
        }
        const auto name = qualifiedName(path);
        const auto* binding = findBinding(scope, current, name, span, report);
        if (!binding) {
            return false;
        }
        path.assign(1, binding->name);
        return true;
    }

    void rewriteExpr(const ModuleScope& scope, ExprPtr& expr, const std::string& current, const Names& locals) {
        if (!expr) {
            return;
        }
        if (expr->kind == ExprKind::CompilerCall && (expr->text == "add" || expr->text == "export")) {
            diagnostics_.error(Stage::Driver, 3, 5, "@" + expr->text + " belongs in a file-scope declaration",
                               expr->span);
        }
        if (expr->kind == ExprKind::Name && rewritePath(scope, current, locals, expr->path, expr->span)) {
            expr->text = expr->path.front();
        }
        // Older programs use dots on namespaces as well as fields and methods.
        if (expr->kind == ExprKind::Member && expr->lhs && expr->rhs) {
            std::vector<std::string> path;
            if (namespacePath(*expr, path) && !locals.contains(path.front())) {
                const auto key = qualifiedName(path);
                const auto* binding = findBinding(scope, current, key, expr->span, true, true);
                if (binding) {
                    expr->kind = ExprKind::Name;
                    expr->path.assign(1, binding->name);
                    expr->text = binding->name;
                    expr->lhs.reset();
                    expr->rhs.reset();
                }
            }
        }
        for (auto& type : expr->typeArgs) {
            rewriteType(scope, type, current, locals);
        }
        rewriteType(scope, expr->targetType, current, locals);
        for (auto& arg : expr->args) {
            rewriteExpr(scope, arg, current, locals);
        }
        for (auto& decorator : expr->decorators) {
            for (auto& arg : decorator.args) {
                rewriteExpr(scope, arg, current, locals);
            }
        }
        rewriteExpr(scope, expr->lhs, current, locals);
        if (expr->kind != ExprKind::Member) {
            rewriteExpr(scope, expr->rhs, current, locals);
        }
        rewriteExpr(scope, expr->third, current, locals);
        if (!expr->stmts.empty()) {
            rewriteBlock(scope, expr->stmts, current, locals);
        }
    }

    static bool namespacePath(const Expr& expr, std::vector<std::string>& path) {
        if (expr.kind == ExprKind::Name && !expr.path.empty()) {
            path = expr.path;
            return true;
        }
        if (expr.kind != ExprKind::Member || expr.text != "." || !expr.lhs || !expr.rhs || expr.rhs->path.size() != 1 ||
            !namespacePath(*expr.lhs, path)) {
            return false;
        }
        path.push_back(expr.rhs->path.front());
        return true;
    }

    void rewriteType(const ModuleScope& scope, TypePtr& type, const std::string& current, const Names& locals) {
        if (!type) {
            return;
        }
        rewritePath(scope, current, {}, type->name, type->span);
        for (auto& argument : type->typeArgs) {
            rewriteType(scope, argument, current, locals);
        }
        rewriteType(scope, type->element, current, locals);
        rewriteExpr(scope, type->size, current, locals);
        for (auto& field : type->fields) {
            rewriteType(scope, field.second, current, locals);
        }
    }

    void rewriteBlock(const ModuleScope& scope, std::vector<StmtPtr>& block, const std::string& current, Names locals) {
        for (auto& stmt : block) {
            rewriteStmt(scope, *stmt, current, locals);
        }
    }

    void rewriteStmt(const ModuleScope& scope, Stmt& stmt, const std::string& current, Names& locals) {
        Names loopLocals;
        if (stmt.init) {
            loopLocals = locals;
            rewriteStmt(scope, *stmt.init, current, loopLocals);
        }
        Names& visible = stmt.init ? loopLocals : locals;
        rewriteExpr(scope, stmt.expr, current, visible);
        rewriteExpr(scope, stmt.cond, current, visible);
        rewriteExpr(scope, stmt.step, current, visible);
        rewriteExpr(scope, stmt.rangeStart, current, visible);
        rewriteExpr(scope, stmt.rangeEnd, current, visible);
        if (stmt.decl) {
            rewriteDecl(scope, *stmt.decl, current, visible);
            for (const auto& var : stmt.decl->vars) {
                visible.insert(var.names.begin(), var.names.end());
            }
        }
        if (!stmt.rangeVar.empty()) {
            loopLocals = locals;
            loopLocals.insert(stmt.rangeVar);
        }
        if (!stmt.body.empty()) {
            rewriteBlock(scope, stmt.body, current, stmt.rangeVar.empty() ? visible : loopLocals);
        }
        if (!stmt.elseBody.empty()) {
            rewriteBlock(scope, stmt.elseBody, current, visible);
        }
        if (!stmt.matchArms.empty()) {
            Names matchLocals = visible;
            matchLocals.insert(stmt.matchVar);
            for (auto& arm : stmt.matchArms) {
                rewriteExpr(scope, arm.cond, current, matchLocals);
                rewriteBlock(scope, arm.body, current, matchLocals);
            }
        }
    }

    void rewriteDecl(const ModuleScope& scope, Decl& decl, const std::string& current, const Names& locals) {
        rewriteType(scope, decl.type, current, locals);
        rewriteExpr(scope, decl.typeExpression, current, locals);
        rewriteExpr(scope, decl.init, current, locals);
        rewriteExpr(scope, decl.value, current, locals);
        for (auto& item : decl.vars) {
            rewriteType(scope, item.type, current, locals);
            rewriteExpr(scope, item.init, current, locals);
        }
        for (auto& variant : decl.variants) {
            Names functionLocals = locals;
            for (auto& param : variant.params) {
                rewriteType(scope, param.type, current, locals);
                rewriteExpr(scope, param.defaultValue, current, locals);
                rewriteExpr(scope, param.count, current, functionLocals);
                functionLocals.insert(param.name);
            }
            if (variant.ret) {
                for (auto& type : variant.ret->types) {
                    rewriteType(scope, type, current, functionLocals);
                }
                for (auto& field : variant.ret->named) {
                    rewriteType(scope, field.type, current, functionLocals);
                    functionLocals.insert(field.name);
                }
                functionLocals.insert(variant.ret->name);
            }
            rewriteExpr(scope, variant.contractCond, current, functionLocals);
            rewriteBlock(scope, variant.body, current, functionLocals);
            rewriteBlock(scope, variant.defaultBody, current, functionLocals);
        }
        Names memberLocals = locals;
        if (decl.kind != DeclKind::Extern) {
            for (const auto& member : decl.members) {
                if (!member->name.empty()) {
                    memberLocals.insert(member->name);
                }
                for (const auto& item : member->vars) {
                    memberLocals.insert(item.names.begin(), item.names.end());
                }
            }
        }
        for (auto& member : decl.members) {
            rewriteDecl(scope, *member, current, memberLocals);
        }
        if (!decl.stmts.empty()) {
            rewriteBlock(scope, decl.stmts, current, locals);
        }
    }

    void addRoot(const std::filesystem::path& path) {
        std::error_code ec;
        auto root = std::filesystem::canonical(path, ec);
        if (!ec) {
            importRoots_.push_back(std::move(root));
        }
    }

    bool permitted(const std::filesystem::path& file) const {
        return std::any_of(importRoots_.begin(), importRoots_.end(), [&](const auto& root) {
            const auto relative = file.lexically_relative(root);
            return !relative.empty() && *relative.begin() != "..";
        });
    }

    bool resolve(const std::string& raw, const std::filesystem::path& baseDir, std::filesystem::path& out) const {
        if (raw.empty() || raw.find('\0') != std::string::npos) {
            return false;
        }
        const std::filesystem::path requested = utf8Path(raw);

        std::vector<std::filesystem::path> candidates;
        auto addCandidate = [&](const std::filesystem::path& path) {
            candidates.push_back(path);
            if (!path.has_extension()) {
                candidates.push_back(std::filesystem::path(path).concat(".n"));
            }
        };

        if (requested.is_absolute()) {
            addCandidate(requested);
        } else {
            addCandidate(baseDir / requested);
            std::error_code ec;
            const auto cwd = std::filesystem::current_path(ec);
            if (!ec) {
                addCandidate(cwd / requested);
            }
            for (const auto& dir : options_.searchDirs) {
                addCandidate(dir / requested);
            }
        }

        std::error_code ec;
        for (const auto& candidate : candidates) {
            if (std::filesystem::is_regular_file(candidate, ec)) {
                out = candidate;
                return true;
            }
        }
        return false;
    }

    std::vector<std::filesystem::path> importRoots_;
    unsigned importDepth_ = 0;
    SourceManager& sources_;
    Diagnostics& diagnostics_;
    const LoaderOptions& options_;
    ModuleScope root_;
    std::map<std::string, ModuleScope> loaded_;
    std::vector<ModuleScope*> loadedOrder_;
    unsigned moduleCounter_ = 0;
    unsigned scopedDefCounter_ = 0;
};

void IncludeLoader::substituteType(TypePtr& type, const TypeArguments& arguments) {
    if (!type) {
        return;
    }
    if (type->kind == AstTypeKind::Named && type->typeArgs.empty()) {
        const auto found = arguments.find(qualifiedName(type->name));
        if (found != arguments.end() && found->second) {
            type = template_detail::clone(*found->second);
            return;
        }
    }
    for (auto& typeArgument : type->typeArgs) {
        substituteType(typeArgument, arguments);
    }
    substituteType(type->element, arguments);
    substituteExpr(type->size, arguments);
    for (auto& field : type->fields) {
        substituteType(field.second, arguments);
    }
}

void IncludeLoader::substituteExpr(ExprPtr& expression, const TypeArguments& arguments) {
    if (!expression) {
        return;
    }
    if (expression->kind == ExprKind::Call && expression->lhs && expression->lhs->kind == ExprKind::Name &&
        expression->lhs->path.size() == 1 && expression->lhs->path.front() == "sizeof" &&
        expression->args.size() == 1 && expression->args.front() && expression->args.front()->kind == ExprKind::Name) {
        const auto found = arguments.find(qualifiedName(expression->args.front()->path));
        if (found != arguments.end() && found->second) {
            expression->targetType = template_detail::clone(*found->second);
        }
    }
    for (auto& type : expression->typeArgs) {
        substituteType(type, arguments);
    }
    substituteType(expression->targetType, arguments);
    if (expression->kind == ExprKind::Name && expression->targetType) {
        expression->text = typeSpelling(*expression->targetType);
        expression->path = {expression->text};
    }
    for (auto& argument : expression->args) {
        substituteExpr(argument, arguments);
    }
    for (auto& decorator : expression->decorators) {
        for (auto& argument : decorator.args) {
            substituteExpr(argument, arguments);
        }
    }
    substituteExpr(expression->lhs, arguments);
    substituteExpr(expression->rhs, arguments);
    substituteExpr(expression->third, arguments);
    for (auto& statement : expression->stmts) {
        substituteStmt(*statement, arguments);
    }
}

void IncludeLoader::substituteStmt(Stmt& statement, const TypeArguments& arguments) {
    substituteExpr(statement.expr, arguments);
    substituteExpr(statement.cond, arguments);
    substituteExpr(statement.step, arguments);
    substituteExpr(statement.rangeStart, arguments);
    substituteExpr(statement.rangeEnd, arguments);
    if (statement.decl) {
        substituteDecl(*statement.decl, arguments);
    }
    if (statement.init) {
        substituteStmt(*statement.init, arguments);
    }
    for (auto& child : statement.body) {
        substituteStmt(*child, arguments);
    }
    for (auto& child : statement.elseBody) {
        substituteStmt(*child, arguments);
    }
    for (auto& arm : statement.matchArms) {
        substituteExpr(arm.cond, arguments);
        for (auto& child : arm.body) {
            substituteStmt(*child, arguments);
        }
    }
}

void IncludeLoader::substituteDecl(Decl& declaration, const TypeArguments& arguments) {
    substituteType(declaration.type, arguments);
    substituteExpr(declaration.typeExpression, arguments);
    substituteExpr(declaration.init, arguments);
    substituteExpr(declaration.value, arguments);
    for (auto& item : declaration.vars) {
        substituteType(item.type, arguments);
        substituteExpr(item.init, arguments);
    }
    for (auto& variant : declaration.variants) {
        for (auto& parameter : variant.params) {
            substituteType(parameter.type, arguments);
            substituteExpr(parameter.defaultValue, arguments);
            substituteExpr(parameter.count, arguments);
        }
        if (variant.ret) {
            for (auto& type : variant.ret->types) {
                substituteType(type, arguments);
            }
            for (auto& named : variant.ret->named) {
                substituteType(named.type, arguments);
            }
        }
        substituteExpr(variant.contractCond, arguments);
        for (auto& statement : variant.body) {
            substituteStmt(*statement, arguments);
        }
        for (auto& statement : variant.defaultBody) {
            substituteStmt(*statement, arguments);
        }
    }
    for (auto& member : declaration.members) {
        substituteDecl(*member, arguments);
    }
    for (auto& statement : declaration.stmts) {
        substituteStmt(*statement, arguments);
    }
}

} // namespace

bool loadIncludes(Module& module, const std::filesystem::path& sourceDir, SourceManager& sources,
                  Diagnostics& diagnostics, const LoaderOptions& options) {
    IncludeLoader loader(sources, diagnostics, options);
    return loader.run(module, sourceDir);
}

} // namespace nlang
