// --==:: N Language. ::==--
// Module: N -> Compiler -> Core -> Plugins

#include "nlang/plugin/plugin.h"

#include "nbindapi/nbindapi.h"
#include "nlang/common/diagnostics.h"
#include "nlang/lexer/lexer.h"
#include "nlang/loader/loader.h"

#include <algorithm>
#include <bit>
#include <exception>
#include <filesystem>
#include <map>
#include <optional>
#include <utility>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace nlang {
namespace {

namespace fs = std::filesystem;
using nbindapi::Syntax;
using Entry = const nbindapi::Plugin* (*)();

constexpr std::uint32_t kPluginSection = 5;
constexpr std::uint32_t kLoadError = 1;
constexpr std::uint32_t kExpansionDiagnostic = 2;
constexpr std::size_t kMaxExpandedBytes = 16 * 1024 * 1024;
constexpr std::size_t kMaxCumulativeBytes = 64 * 1024 * 1024;
constexpr unsigned kMaxExpansionPasses = 64;

std::string pathText(const fs::path& path) {
    const auto encoded = path.u8string();
    return {encoded.begin(), encoded.end()};
}

class Library {
public:
    Library() = default;
    Library(const Library&) = delete;
    Library& operator=(const Library&) = delete;

    Library(Library&& other) noexcept : handle_(std::exchange(other.handle_, nullptr)) {}

    ~Library() {
        if (!handle_) {
            return;
        }
#ifdef _WIN32
        FreeLibrary(handle_);
#else
        dlclose(handle_);
#endif
    }

    bool open(const fs::path& path, std::string& error) {
#ifdef _WIN32
        handle_ =
            LoadLibraryExW(path.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
        if (!handle_) {
            error = "Windows loader error " + std::to_string(GetLastError());
        }
#else
        handle_ = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
        if (!handle_) {
            error = dlerror();
        }
#endif
        return handle_ != nullptr;
    }

    Entry entry() const {
#ifdef _WIN32
        return std::bit_cast<Entry>(GetProcAddress(handle_, "nbindapi_plugin_v1"));
#else
        return reinterpret_cast<Entry>(dlsym(handle_, "nbindapi_plugin_v1"));
#endif
    }

private:
#ifdef _WIN32
    HMODULE handle_ = nullptr;
#else
    void* handle_ = nullptr;
#endif
};

std::optional<fs::path> existingLibrary(const fs::path& path) {
    std::error_code error;
    if (!fs::is_regular_file(path, error)) {
        return std::nullopt;
    }
    auto actual = fs::canonical(path, error);
    if (error) {
        return std::nullopt;
    }
    return actual;
}

std::optional<fs::path> findLibrary(const fs::path& name, const std::vector<fs::path>& directories) {
#ifdef _WIN32
    constexpr auto suffix = ".dll";
#elif defined(__APPLE__)
    constexpr auto suffix = ".dylib";
#else
    constexpr auto suffix = ".so";
#endif
    const auto base = name.filename();
    std::vector<fs::path> candidates{base};
    if (!pathText(base).ends_with(suffix)) {
        candidates.push_back(fs::path(base).concat(suffix));
    }
#ifndef _WIN32
    if (!pathText(base).starts_with("lib")) {
        candidates.push_back(fs::path("lib").concat(candidates.back().native()));
    }
#endif

    if (name.has_parent_path()) {
        for (const auto& candidate : candidates) {
            if (auto path = existingLibrary(name.parent_path() / candidate)) {
                return path;
            }
        }
        return std::nullopt;
    }
    for (const auto& directory : directories) {
        for (const auto& candidate : candidates) {
            if (auto path = existingLibrary(directory / candidate)) {
                return path;
            }
        }
    }
    for (const auto& candidate : candidates) {
        if (auto path = existingLibrary(candidate)) {
            return path;
        }
    }
    return std::nullopt;
}

struct Expansion {
    nbindapi::Expand callback;
    void* user;
};

using Expansions = std::map<std::string, Expansion, std::less<>>;

bool validText(nbindapi::Text text) {
    return text.data != nullptr || text.size == 0;
}

bool identifier(std::string_view name) {
    if (name.empty()) {
        return false;
    }
    const auto letter = [](unsigned char ch) {
        return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || ch == '_' || ch >= 0x80;
    };
    return letter(name.front()) && std::all_of(name.begin() + 1, name.end(), [&](unsigned char ch) {
               return letter(ch) || (ch >= '0' && ch <= '9');
           });
}

struct Registration {
    Expansions& directives;
    Expansions& keywords;
    const Expansions& existingDirectives;
    const Expansions& existingKeywords;
    std::string error;

    static bool add(void* context, Syntax syntax, nbindapi::Text name, nbindapi::Expand callback, void* user) {
        auto& registration = *static_cast<Registration*>(context);
        if (!validText(name) || !identifier(name.view()) || !callback ||
            (syntax != Syntax::Directive && syntax != Syntax::Keyword)) {
            registration.error = "invalid expansion registration";
            return false;
        }

        const std::string_view word = name.view();
        const bool directive = syntax == Syntax::Directive;
        auto& destination = directive ? registration.directives : registration.keywords;
        const auto& existing = directive ? registration.existingDirectives : registration.existingKeywords;
        if (keywordKind(word) != TokenKind::Invalid ||
            (directive && (word == "add" || word == "def" || word == "del" || word == "export" || word == "extern" ||
                           word == "preset" || word == "use"))) {
            registration.error = "reserved expansion name '" + std::string(word) + "'";
            return false;
        }
        if (destination.contains(word) || existing.contains(word)) {
            registration.error = "duplicate expansion name '" + std::string(word) + "'";
            return false;
        }
        destination.emplace(word, Expansion{callback, user});
        return true;
    }
};

struct ExpansionResult {
    Diagnostics& diagnostics;
    SourceSpan span;
    std::optional<std::string> replacement;

    static bool replace(void* context, nbindapi::Text source) {
        auto& self = *static_cast<ExpansionResult*>(context);
        if (self.replacement || !validText(source) || source.size > kMaxExpandedBytes ||
            source.view().find('\0') != std::string_view::npos) {
            error(context, nbindapi::text("invalid plugin replacement"));
            return false;
        }
        self.replacement.emplace(source.view());
        return true;
    }

    static void warning(void* context, nbindapi::Text message) {
        auto& self = *static_cast<ExpansionResult*>(context);
        if (!validText(message)) {
            error(context, nbindapi::text("invalid plugin warning"));
            return;
        }
        self.diagnostics.warn(Stage::Driver, kPluginSection, kExpansionDiagnostic, std::string(message.view()),
                              self.span);
    }

    static void error(void* context, nbindapi::Text message) {
        auto& self = *static_cast<ExpansionResult*>(context);
        const auto description = validText(message) ? message.view() : "invalid plugin error message";
        self.diagnostics.error(Stage::Driver, kPluginSection, kExpansionDiagnostic, std::string(description),
                               self.span);
    }
};

bool qualifiedOrDeclared(const std::vector<Token>& tokens, std::size_t index) {
    if (index == 0) {
        return false;
    }
    switch (tokens[index - 1].kind) {
    case TokenKind::At:
    case TokenKind::Dollar:
    case TokenKind::Dot:
    case TokenKind::FatArrow:
    case TokenKind::ColonColon:
    case TokenKind::KwDot:
    case TokenKind::KwOper:
        return true;
    default:
        return index >= 2 && tokens[index - 1].kind == TokenKind::Bang && tokens[index - 2].kind == TokenKind::At;
    }
}

std::optional<std::size_t> closingParen(const std::vector<Token>& tokens, std::size_t open) {
    std::vector<TokenKind> closing{TokenKind::RParen};
    for (std::size_t i = open + 1; i < tokens.size(); ++i) {
        switch (tokens[i].kind) {
        case TokenKind::LParen:
            closing.push_back(TokenKind::RParen);
            break;
        case TokenKind::LBrace:
            closing.push_back(TokenKind::RBrace);
            break;
        case TokenKind::LBracket:
            closing.push_back(TokenKind::RBracket);
            break;
        case TokenKind::RParen:
        case TokenKind::RBrace:
        case TokenKind::RBracket:
            if (tokens[i].kind != closing.back()) {
                return std::nullopt;
            }
            closing.pop_back();
            if (closing.empty()) {
                return i;
            }
            break;
        default:
            break;
        }
    }
    return std::nullopt;
}

} // namespace

struct PluginRegistry::State {
    std::vector<Library> libraries;
    std::vector<fs::path> files;
    Expansions directives;
    Expansions keywords;
};

PluginRegistry::PluginRegistry() : state_(std::make_unique<State>()) {}

PluginRegistry::~PluginRegistry() = default;

bool PluginRegistry::load(const std::vector<std::string>& names, const std::vector<std::string>& paths,
                          Diagnostics& diagnostics) {
    const auto fail = [&](std::string message) {
        diagnostics.error(Stage::Driver, kPluginSection, kLoadError, std::move(message));
        return false;
    };

    std::vector<fs::path> directories;
    std::vector<fs::path> libraries;
    for (const auto& path : paths) {
        const auto native = utf8Path(path);
        std::error_code error;
        if (fs::is_directory(native, error)) {
            directories.push_back(native);
        } else if (auto library = existingLibrary(native)) {
            libraries.push_back(std::move(*library));
        } else {
            return fail("plugin path '" + path + "' is neither a directory nor a library file");
        }
    }
    for (const auto& name : names) {
        auto path = findLibrary(utf8Path(name), directories);
        if (!path) {
            return fail("cannot find plugin '" + name + "'");
        }
        libraries.push_back(std::move(*path));
    }

    State pending;
    for (const auto& path : libraries) {
        if (std::find(state_->files.begin(), state_->files.end(), path) != state_->files.end() ||
            std::find(pending.files.begin(), pending.files.end(), path) != pending.files.end()) {
            continue;
        }
        const std::string label = "plugin '" + pathText(path) + "': ";
        Library library;
        std::string error;
        if (!library.open(path, error)) {
            return fail(label + error);
        }
        const Entry entry = library.entry();
        if (!entry) {
            return fail(label + "missing nbindapi_plugin_v1 entry point");
        }
        try {
            const auto* descriptor = entry();
            if (!descriptor || descriptor->abi_version != nbindapi::abi_version ||
                descriptor->struct_size < sizeof(nbindapi::Plugin) || !descriptor->initialize) {
                return fail(label + "incompatible nbindapi ABI or invalid descriptor");
            }
            Registration registration{pending.directives, pending.keywords, state_->directives, state_->keywords, {}};
            const nbindapi::Host host{nbindapi::abi_version, sizeof(nbindapi::Host), &registration, Registration::add};
            const bool initialized = descriptor->initialize(&host);
            if (!registration.error.empty()) {
                return fail(label + registration.error);
            }
            if (!initialized) {
                return fail(label + "initialization failed");
            }
        } catch (const std::exception& exception) {
            return fail(label + "initialization threw: " + exception.what());
        } catch (...) {
            return fail(label + "initialization threw an exception");
        }
        pending.files.push_back(path);
        pending.libraries.push_back(std::move(library));
    }

    state_->files.reserve(state_->files.size() + pending.files.size());
    state_->libraries.reserve(state_->libraries.size() + pending.libraries.size());
    for (auto& path : pending.files) {
        state_->files.push_back(std::move(path));
    }
    for (auto& library : pending.libraries) {
        state_->libraries.push_back(std::move(library));
    }
    state_->directives.merge(pending.directives);
    state_->keywords.merge(pending.keywords);
    return true;
}

SourceId PluginRegistry::expand(SourceManager& sources, SourceId source, Diagnostics& diagnostics) const {
    if (state_->directives.empty() && state_->keywords.empty()) {
        return source;
    }
    const auto fail = [&](std::string message, SourceSpan span) {
        diagnostics.error(Stage::Driver, kPluginSection, kExpansionDiagnostic, std::move(message), span);
        return source;
    };

    std::size_t generatedBytes = 0;
    for (unsigned pass = 0; pass <= kMaxExpansionPasses; ++pass) {
        Diagnostics scratch;
        const auto tokens = Lexer(sources, source, scratch).tokenize();
        if (scratch.hasErrors()) {
            return source;
        }
        const SourceFile& file = sources.file(source);
        std::string expanded;
        std::size_t consumed = 0;
        for (std::size_t i = 0; i + 1 < tokens.size(); ++i) {
            const bool directive = tokens[i].kind == TokenKind::At;
            const bool critical = directive && tokens[i + 1].kind == TokenKind::Bang;
            const std::size_t nameAt = i + (directive ? 1 : 0) + (critical ? 1 : 0);
            if (nameAt >= tokens.size() || tokens[nameAt].kind != TokenKind::Identifier) {
                continue;
            }
            const auto name = tokenText(file, tokens[nameAt]);
            const auto& definitions = directive ? state_->directives : state_->keywords;
            const auto found = definitions.find(name);
            if (found == definitions.end()) {
                continue;
            }
            const std::size_t open = nameAt + 1;
            if (!directive && (tokens[open].kind != TokenKind::LParen || qualifiedOrDeclared(tokens, i))) {
                continue;
            }
            const SourceSpan start = tokens[i].span(source);
            if (tokens[open].kind != TokenKind::LParen) {
                return fail("expected '(' after plugin directive '" + std::string(name) + "'", start);
            }
            const auto close = closingParen(tokens, open);
            if (!close) {
                return fail("unbalanced delimiters in plugin invocation '" + std::string(name) + "'", start);
            }
            if (pass == kMaxExpansionPasses) {
                return fail("plugin expansion exceeded the pass limit", start);
            }

            const std::size_t begin = tokens[i].offset;
            const std::size_t end = tokens[*close].offset + tokens[*close].length;
            const std::size_t argumentStart = tokens[open].offset + tokens[open].length;
            const auto location = sources.lineCol(source, start.offset);
            const nbindapi::Invocation invocation{
                directive ? Syntax::Directive : Syntax::Keyword,
                nbindapi::text(name),
                nbindapi::text(file.text().substr(argumentStart, tokens[*close].offset - argumentStart)),
                nbindapi::text(file.text().substr(begin, end - begin)),
                nbindapi::text(file.path),
                location.line,
                location.column,
                critical,
            };
            const SourceSpan span{source, start.offset, static_cast<std::uint32_t>(end - begin)};
            ExpansionResult result{diagnostics, span, std::nullopt};
            const nbindapi::Result output{&result, ExpansionResult::replace, ExpansionResult::warning,
                                          ExpansionResult::error};
            const auto errors = diagnostics.errorCount();
            try {
                found->second.callback(found->second.user, &invocation, &output);
            } catch (const std::exception& exception) {
                return fail("plugin expansion '" + std::string(name) + "' threw: " + exception.what(), span);
            } catch (...) {
                return fail("plugin expansion '" + std::string(name) + "' threw an exception", span);
            }
            if (diagnostics.errorCount() != errors) {
                return source;
            }
            if (!result.replacement) {
                return fail("plugin expansion '" + std::string(name) + "' returned no source", span);
            }
            if (result.replacement->size() + begin - consumed + expanded.size() + 2 > kMaxExpandedBytes) {
                return fail("plugin expansion exceeded the source size limit", span);
            }

            expanded.append(file.text().substr(consumed, begin - consumed));
            expanded.push_back(' ');
            expanded.append(*result.replacement);
            expanded.push_back(' ');
            consumed = end;
            i = *close;
        }
        if (consumed == 0) {
            return source;
        }
        if (expanded.size() + file.content.size() - consumed > kMaxExpandedBytes ||
            generatedBytes + expanded.size() + file.content.size() - consumed > kMaxCumulativeBytes) {
            return fail("plugin expansion exceeded the source size limit", SourceSpan{source, 0, 0});
        }
        expanded.append(file.text().substr(consumed));
        if (expanded == file.content) {
            return fail("plugin expansion did not change the source", SourceSpan{source, 0, 0});
        }
        generatedBytes += expanded.size();
        const auto next = sources.addFile(file.path, std::move(expanded));
        if (next == kInvalidSourceId) {
            return fail("plugin expansion exceeded the total source size limit", SourceSpan{source, 0, 0});
        }
        source = next;
    }
    return source;
}

} // namespace nlang
