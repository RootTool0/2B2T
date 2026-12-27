// --==:: N Language. ::==--
// Module: N -> Compiler -> Driver

#include "nlang/ast/ast.h"
#include "nlang/codegen/codegen.h"
#include "nlang/common/diagnostics.h"
#include "nlang/common/source.h"
#include "nlang/lexer/lexer.h"
#include "nlang/llvm/selftest.h"
#include "nlang/llvm/target.h"
#include "nlang/loader/loader.h"
#include "nlang/mir/mir.h"
#include "nlang/parser/parser.h"
#include "nlang/pipeline/backend.h"
#include "nlang/plugin/plugin.h"
#include "nlang/sema/forward_check.h"
#include "nlang/sema/sema.h"
#include "nlang/version.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <filesystem>
#include <fstream>
#include <optional>
#include <random>
#include <string>
#include <vector>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include <sys/wait.h>
#endif

namespace {

class TemporaryDirectory {
public:
    TemporaryDirectory() = default;
    TemporaryDirectory(const TemporaryDirectory&) = delete;
    TemporaryDirectory& operator=(const TemporaryDirectory&) = delete;

    ~TemporaryDirectory() {
        if (!path_.empty()) {
            std::error_code ignored;
            std::filesystem::remove_all(path_, ignored);
        }
    }

    bool create(std::string& error) {
        std::error_code status;
        const auto root = std::filesystem::temp_directory_path(status);
        if (status) {
            error = status.message();
            return false;
        }
        try {
            std::random_device random;
            for (unsigned attempt = 0; attempt < 128; ++attempt) {
                const auto candidate = root / ("nlang_" + std::to_string(random()) + "_" + std::to_string(random()) +
                                               "_" + std::to_string(random()));
                if (std::filesystem::create_directory(candidate, status)) {
                    path_ = candidate;
                    std::filesystem::permissions(path_, std::filesystem::perms::owner_all,
                                                 std::filesystem::perm_options::replace, status);
                    if (status) {
                        error = status.message();
                        return false;
                    }
                    return true;
                }
                if (status && status != std::errc::file_exists) {
                    error = status.message();
                    return false;
                }
                status.clear();
            }
        } catch (const std::exception& exception) {
            error = exception.what();
            return false;
        }
        error = "unable to create an exclusive temporary directory";
        return false;
    }

    const std::filesystem::path& path() const {
        return path_;
    }

private:
    std::filesystem::path path_;
};

struct CliOptions {
    bool dumpTokens = false;
    bool dumpAst = false;
    bool check = false;
    bool run = false;
    bool emitLLVM = false;
    bool emitObj = false;
    bool verbose = false;
    bool debugInfo = false;
    bool postprocess = true;
    bool acec = true;
    bool forwardCheck = true;
    nlang::ColorMode color = nlang::ColorMode::Auto;
    int optLevel = 0;
    std::string input;
    std::string output;
    std::string cc;
    std::string target = nlang::defaultTargetTriple();
    std::string stdlibDir;
    std::vector<std::string> includeDirs;
    std::vector<std::string> linkDirs;
    std::vector<std::string> linkLibs;
    std::vector<std::string> linkArgs;
    std::vector<std::string> defines;
    std::vector<std::string> pluginNames;
    std::vector<std::string> pluginDirs;
};

void printDriverDiagnostic(nlang::ColorMode color, unsigned section, unsigned code, std::string message,
                           nlang::Severity severity = nlang::Severity::Error) {
    nlang::printDiagnostic(stderr, {nlang::Stage::Driver, section, code, std::move(message), {}, severity}, color);
}

void printBanner(nlang::ColorMode mode) {
    const bool color = nlang::terminalColorEnabled(stdout, mode);
    std::printf("%sN Language Compiler%s - %s. (Windows/Linux, x86-64/AArch64)\n",
                nlang::terminalStyle(nlang::TextStyle::Accent, color),
                nlang::terminalStyle(nlang::TextStyle::Reset, color), nlang::kPrototypeTag);
    std::printf("%s--++==::+-%s\n", nlang::terminalStyle(nlang::TextStyle::Muted, color),
                nlang::terminalStyle(nlang::TextStyle::Reset, color));
}

void printHelp(nlang::ColorMode color) {
    printBanner(color);
    std::printf("\n");
    std::printf("Usage: nlang [options] [file.n]\n");
    std::printf("\n");
    std::printf("Options:\n");
    std::printf("  -o <file>          Output executable/object/IR path.\n");
    std::printf("  -O<0..4>           LLVM optimization level (default: 0).\n");
    std::printf("  -c, --emit-obj     Emit object file and skip linking.\n");
    std::printf("  --emit-llvm        Emit LLVM IR instead of an executable.\n");
    std::printf("  -I <dir>           Add @add/include search directory.\n");
    std::printf("  --include-dir <d>  Same as -I.\n");
    std::printf("  --stdlib-dir <d>   Override stdlib directory.\n");
    std::printf("  -L <dir>           Add linker library search directory.\n");
    std::printf("  --link-dir <d>     Same as -L.\n");
    std::printf("  -l <name>          Link library (passes -l<name>).\n");
    std::printf("  --link-lib <name>  Same as -l.\n");
    std::printf("  -Wl,<arg>          Pass raw argument to linker/clang.\n");
    std::printf("  --link-arg <arg>   Pass raw argument to linker/clang.\n");
    std::printf("  --cc <path>        C/C++ linker driver (default: clang++).\n");
    std::printf("  --target <triple>  LLVM target triple (default: %s).\n", nlang::defaultTargetTriple().c_str());
    std::printf("  -DNAME[=VALUE]     Define compiler macro (@def-style, WIP).\n");
    std::printf("  -g                 Pass debug info flag to linker/clang.\n");
    std::printf("  -v, --verbose      Print tool commands.\n");
    std::printf("  --dump-tokens      Print the token stream and exit.\n");
    std::printf("  --dump-ast         Print the parsed AST and exit.\n");
    std::printf("  --check            Parse and type-check without codegen.\n");
    std::printf("  -p, --plugin <p>   Load an nbindapi plugin by file or name.\n");
    std::printf("  -P, --plugin-dir <p> Add a search directory or load a plugin file.\n");
    std::printf("  --color=MODE       Color output (auto, always, never).\n");
    std::printf("  --no-color         Disable terminal colors.\n");
    std::printf("  --[no-]forward-check  Enable or disable source safety analysis (enabled).\n");
    std::printf("  --[no-]acec        Enable or disable LLVM safety analysis (enabled).\n");
    std::printf("  --run              Run the produced executable.\n");
    std::printf("  --[no-]postprocess Enable or disable LLVM and link post-processing (enabled).\n");
    std::printf("  --llvm-selftest    Check the bundled LLVM-C backend.\n");
    std::printf("  --version          Print the compiler version.\n");
    std::printf("  --help             Show this help.\n");
    std::printf("\n");
    std::printf("The front end is under construction; see docs/ROADMAP.md.\n");
}

bool isOption(const char* arg, const char* name) {
    return std::strcmp(arg, name) == 0;
}

bool startsWith(const char* arg, const char* prefix) {
    return std::strncmp(arg, prefix, std::strlen(prefix)) == 0;
}

std::string quote(const std::string& text) {
#ifdef _WIN32
    return "\"" + text + "\"";
#else
    std::string result = "'";
    for (char character : text) {
        result += character == '\'' ? "'\\''" : std::string(1, character);
    }
    return result + "'";
#endif
}

int executeCommand(const std::string& command) {
    const int result = std::system(command.c_str());
#ifdef _WIN32
    return result;
#else
    if (result == -1) {
        return -1;
    }
    if (WIFEXITED(result)) {
        return WEXITSTATUS(result);
    }
    if (WIFSIGNALED(result)) {
        return 128 + WTERMSIG(result);
    }
    return 1;
#endif
}

std::string defaultStdlibDir() {
    std::error_code status;
    std::filesystem::path executable;
#ifdef _WIN32
    std::wstring filename(32768, L'\0');
    const DWORD length = GetModuleFileNameW(nullptr, filename.data(), static_cast<DWORD>(filename.size()));
    if (length > 0 && length < filename.size()) {
        filename.resize(length);
        executable = filename;
    }
#else
    executable = std::filesystem::read_symlink("/proc/self/exe", status);
#endif
    if (!executable.empty()) {
        const auto bundled = executable.parent_path() / "stdlib";
        if (std::filesystem::is_directory(bundled / "n", status)) {
            const auto encoded = bundled.u8string();
            return std::string(encoded.begin(), encoded.end());
        }
    }
    std::string dir = NLANG_STDLIB_DIR;
    if (dir.size() >= 2 && dir.front() == '"' && dir.back() == '"') {
        dir = dir.substr(1, dir.size() - 2);
    }
    return dir;
}

nlang::LoaderOptions makeLoaderOptions(const CliOptions& cli, const nlang::PluginRegistry& plugins) {
    nlang::LoaderOptions options;
    for (const std::string& dir : cli.includeDirs) {
        options.searchDirs.emplace_back(nlang::utf8Path(dir));
    }
    const std::filesystem::path stdlib = nlang::utf8Path(cli.stdlibDir.empty() ? defaultStdlibDir() : cli.stdlibDir);
    options.searchDirs.emplace_back(stdlib);
    options.targetPlatform = nlang::isLinuxTarget(cli.target) ? "linux" : "windows";
    options.plugins = &plugins;
    options.preloadDirs.emplace_back(stdlib / "n");
    return options;
}

std::filesystem::path sourceDirectory(const std::string& input) {
    std::filesystem::path dir = std::filesystem::path(input).parent_path();
    if (dir.empty()) {
        dir = std::filesystem::current_path();
    }
    return dir;
}

std::optional<nlang::SourceId> loadInput(nlang::SourceManager& sources, const std::string& input,
                                         const CliOptions& cli) {
    std::string error;
    const auto id = sources.loadFile(input, error);
    if (!id) {
        printDriverDiagnostic(cli.color, 1, 1, error);
    }
    return id;
}

int compileFile(const std::string& input, const CliOptions& cli, const nlang::PluginRegistry& plugins) {
    if (cli.run && !nlang::isHostTarget(cli.target)) {
        printDriverDiagnostic(cli.color, 4, 4, "--run requires a native target (requested " + cli.target + ")");
        return 2;
    }
    const bool windowsTarget = nlang::isWindowsTarget(cli.target);
    const std::string objectExtension = windowsTarget ? ".obj" : ".o";
    nlang::SourceManager sources;
    nlang::Diagnostics diagnostics;

    std::string error;
    const auto original = loadInput(sources, input, cli);
    if (!original) {
        return 2;
    }
    const auto id = plugins.expand(sources, *original, diagnostics);
    if (diagnostics.hasErrors()) {
        diagnostics.printAll(stderr, sources, cli.color);
        return 1;
    }

    nlang::Lexer lexer(sources, id, diagnostics);
    nlang::Parser parser(sources, id, lexer.tokenize(), diagnostics);
    nlang::Module module = parser.parseModule();
    if (diagnostics.hasErrors()) {
        diagnostics.printAll(stderr, sources, cli.color);
        return 1;
    }

    nlang::LoaderOptions loaderOptions = makeLoaderOptions(cli, plugins);
    std::filesystem::path sourceDir = sourceDirectory(input);
    nlang::loadIncludes(module, sourceDir, sources, diagnostics, loaderOptions);
    if (diagnostics.hasErrors()) {
        diagnostics.printAll(stderr, sources, cli.color);
        return 1;
    }

    nlang::Analyzer analyzer(module, sources, id, diagnostics);
    if (!analyzer.analyze() || diagnostics.hasErrors()) {
        diagnostics.printAll(stderr, sources, cli.color);
        return 1;
    }

    if (cli.forwardCheck) {
        nlang::runForwardChecks(module, analyzer.model(), diagnostics);
    }
    if (diagnostics.hasErrors()) {
        diagnostics.printAll(stderr, sources, cli.color);
        return 1;
    }

    nlang::optimizeModule(module);

    nlang::Codegen codegen(module, analyzer.model(), sources, id, diagnostics);
    codegen.setOptimizationLevel(cli.optLevel);
    codegen.setTargetTriple(cli.target);
    const bool internalizeImports =
        cli.postprocess && cli.optLevel > 0 && !cli.emitObj && !cli.emitLLVM && cli.linkArgs.empty();
    if (!codegen.generate(internalizeImports) || diagnostics.hasErrors()) {
        diagnostics.printAll(stderr, sources, cli.color);
        return 1;
    }

    const nlang::BackendPipelineOptions pipelineOptions{cli.optLevel, cli.acec, cli.postprocess};
    if (!nlang::runBackendPipeline(codegen.module(), codegen.targetMachine(), pipelineOptions, diagnostics, error)) {
        diagnostics.printAll(stderr, sources, cli.color);
        if (!diagnostics.hasErrors()) {
            printDriverDiagnostic(cli.color, 2, 1, error);
        }
        return 1;
    }

    bool hasMain = false;
    for (const auto& d : module.decls) {
        if (d && d->name == "main") {
            hasMain = true;
            break;
        }
    }
    bool emitObjFinal = cli.emitObj;
    if (!cli.emitObj && !cli.emitLLVM && !hasMain) {
        emitObjFinal = true;
        diagnostics.warn(nlang::Stage::Driver, 2, 6, "no 'main' found, emitting object file instead of executable");
    }

    std::filesystem::path output;
    if (!cli.output.empty()) {
        output = cli.output;
    } else {
        output = std::filesystem::path(input);
        output.replace_extension(cli.emitLLVM ? ".ll"
                                              : (emitObjFinal ? objectExtension : (windowsTarget ? ".exe" : "")));
    }

    if (cli.emitLLVM) {
        if (!codegen.emitIR(output.string(), error)) {
            diagnostics.printAll(stderr, sources, cli.color);
            printDriverDiagnostic(cli.color, 2, 7, error);
            return 1;
        }
        diagnostics.printAll(stderr, sources, cli.color);
        std::printf("Wrote LLVM IR: %s\n", output.string().c_str());
        return 0;
    }

    if (emitObjFinal) {
        if (!codegen.emitObject(output.string(), error)) {
            diagnostics.printAll(stderr, sources, cli.color);
            printDriverDiagnostic(cli.color, 2, 2, error);
            return 1;
        }
        diagnostics.printAll(stderr, sources, cli.color);
        std::printf("Wrote object: %s\n", output.string().c_str());
        return 0;
    }

    std::error_code ec;
    TemporaryDirectory temporary;
    if (!temporary.create(error)) {
        diagnostics.printAll(stderr, sources, cli.color);
        printDriverDiagnostic(cli.color, 2, 5, error);
        return 1;
    }
    const auto& tempDir = temporary.path();
    const auto objPath = tempDir / ("module" + objectExtension);

    if (!codegen.emitObject(objPath.string(), error)) {
        diagnostics.printAll(stderr, sources, cli.color);
        printDriverDiagnostic(cli.color, 2, 2, error);
        return 1;
    }

    diagnostics.printAll(stderr, sources, cli.color);

    std::string clang = cli.cc.empty() ? std::string(NLANG_DEFAULT_CLANG) : cli.cc;
    if (clang.size() >= 2 && clang.front() == '"' && clang.back() == '"') {
        clang = clang.substr(1, clang.size() - 2);
    }
    if (clang.empty() || clang.find("NOTFOUND") != std::string::npos) {
        clang = "clang++";
    }

    std::string common;
#ifdef _WIN32
    common = "call ";
#endif
    common += quote(clang) + " --target=" + quote(cli.target) + " " + quote(objPath.string()) + " -o " +
              quote(output.string());
    if (cli.debugInfo) {
        common += " -g";
    }
    for (const std::string& dir : cli.linkDirs) {
        common += " -L" + quote(dir);
    }
    for (const std::string& lib : codegen.externLibraries()) {
        common += " -l" + quote(lib);
    }
    for (const std::string& lib : cli.linkLibs) {
        common += " -l" + quote(lib);
    }
    if (nlang::isLinuxTarget(cli.target)) {
        // Keep explicit libraries (including constructors) in their original
        // order. Only trim the default runtime dependencies of a normal link.
        if (cli.postprocess && cli.linkArgs.empty()) {
            common += " -Wl,--as-needed";
        }
        common += " -lm";
    }
    for (const std::string& arg : cli.linkArgs) {
        common += " " + arg;
    }

    int linkResult = -1;
    // Probe a CRT-free link only for Win32 libraries. Third-party DLLs may need CRT startup.
    // If the program references CRT symbols, retry with the normal linker flags.
    bool thirdPartyLib = !cli.linkLibs.empty();
    for (const std::string& lib : codegen.externLibraries()) {
        if (lib != "kernel32" && lib != "user32") {
            thirdPartyLib = true;
        }
    }
    if (cli.postprocess && !thirdPartyLib && windowsTarget && cli.target.starts_with("x86_64-") &&
        cli.target.find("-msvc") != std::string::npos) {
        const std::filesystem::path stubPath = tempDir / "nlang_dos_stub.bin";
        if (!std::filesystem::exists(stubPath, ec)) {
            unsigned char bytes[64] = {};
            bytes[0] = 'M';
            bytes[1] = 'Z';
            bytes[0x3C] = 0x40; // e_lfanew: PE header right after the stub
            std::ofstream stub(stubPath, std::ios::binary);
            stub.write(reinterpret_cast<const char*>(bytes), sizeof(bytes));
        }
        std::string probe = common +
                            " -Wl,/ENTRY:main -Wl,/NODEFAULTLIB"
                            " -Wl,/OPT:REF -Wl,/OPT:ICF"
                            " -Wl,/MERGE:.rdata=.text -Wl,/MERGE:.pdata=.text"
                            " " +
                            quote("-Wl,/STUB:" + stubPath.string());
        // Sub-page alignment only for a bare `main`: it is what gets an empty
        // program below 1 KB, but it is not safe once data relocations exist.
        if (codegen.isTrivialImage()) {
            probe += " -Wl,/ALIGN:4 -Wl,/FILEALIGN:4 -Wl,/FIXED";
        }
        probe += " -lkernel32";
#ifdef _WIN32
        probe += " >nul 2>&1";
#else
        probe += " >/dev/null 2>&1";
#endif
        if (cli.verbose) {
            std::fprintf(stderr, "[nlang] link probe: %s\n", probe.c_str());
        }
        linkResult = executeCommand(probe);
    }
    if (linkResult != 0) {
        const std::string command = common;
        if (cli.verbose) {
            std::fprintf(stderr, "[nlang] link: %s\n", command.c_str());
        }
        linkResult = executeCommand(command);
    }

    if (linkResult != 0) {
        printDriverDiagnostic(cli.color, 2, 3, "linking failed (exit code " + std::to_string(linkResult) + ")");
        return 1;
    }

    std::printf("Built: %s\n", output.string().c_str());

    if (cli.run) {
        const std::string runCommand = quote(std::filesystem::absolute(output).string());
        if (cli.verbose) {
            std::fprintf(stderr, "[nlang] run: %s\n", runCommand.c_str());
        }
        const int runResult = executeCommand(runCommand);
        if (runResult == -1) {
            printDriverDiagnostic(cli.color, 2, 4, "cannot run the executable");
            return 1;
        }
        return runResult;
    }

    return 0;
}

int checkFile(const std::string& input, const CliOptions& cli, const nlang::PluginRegistry& plugins) {
    nlang::SourceManager sources;
    nlang::Diagnostics diagnostics;

    const auto original = loadInput(sources, input, cli);
    if (!original) {
        return 2;
    }
    const auto id = plugins.expand(sources, *original, diagnostics);
    if (diagnostics.hasErrors()) {
        diagnostics.printAll(stderr, sources, cli.color);
        return 1;
    }

    nlang::Lexer lexer(sources, id, diagnostics);
    nlang::Parser parser(sources, id, lexer.tokenize(), diagnostics);
    nlang::Module module = parser.parseModule();

    if (diagnostics.hasErrors()) {
        diagnostics.printAll(stderr, sources, cli.color);
        return 1;
    }

    nlang::LoaderOptions loaderOptions = makeLoaderOptions(cli, plugins);
    std::filesystem::path sourceDir = sourceDirectory(input);
    nlang::loadIncludes(module, sourceDir, sources, diagnostics, loaderOptions);
    if (diagnostics.hasErrors()) {
        diagnostics.printAll(stderr, sources, cli.color);
        return 1;
    }

    nlang::Analyzer analyzer(module, sources, id, diagnostics);
    const bool ok = analyzer.analyze();
    if (cli.forwardCheck && ok && !diagnostics.hasErrors()) {
        nlang::runForwardChecks(module, analyzer.model(), diagnostics);
    }
    if (!ok || diagnostics.hasErrors()) {
        diagnostics.printAll(stderr, sources, cli.color);
        return 1;
    }

    diagnostics.printAll(stderr, sources, cli.color);
    std::printf("Check passed: %s\n", input.c_str());
    return 0;
}

int dumpAst(const std::string& input, const CliOptions& cli, const nlang::PluginRegistry& plugins) {
    nlang::SourceManager sources;
    nlang::Diagnostics diagnostics;

    const auto original = loadInput(sources, input, cli);
    if (!original) {
        return 2;
    }
    const auto id = plugins.expand(sources, *original, diagnostics);
    if (diagnostics.hasErrors()) {
        diagnostics.printAll(stderr, sources, cli.color);
        return 1;
    }

    nlang::Lexer lexer(sources, id, diagnostics);
    auto tokens = lexer.tokenize();
    nlang::Parser parser(sources, id, std::move(tokens), diagnostics);
    const nlang::Module module = parser.parseModule();

    if (diagnostics.hasErrors()) {
        diagnostics.printAll(stderr, sources, cli.color);
        return 1;
    }

    diagnostics.printAll(stderr, sources, cli.color);
    std::fputs(nlang::dumpModule(module, sources, id).c_str(), stdout);
    return 0;
}

int dumpTokens(const std::string& input, const CliOptions& cli, const nlang::PluginRegistry& plugins) {
    nlang::SourceManager sources;
    nlang::Diagnostics diagnostics;

    const auto original = loadInput(sources, input, cli);
    if (!original) {
        return 2;
    }
    const auto id = plugins.expand(sources, *original, diagnostics);
    if (diagnostics.hasErrors()) {
        diagnostics.printAll(stderr, sources, cli.color);
        return 1;
    }

    nlang::Lexer lexer(sources, id, diagnostics);
    const auto tokens = lexer.tokenize();

    for (const nlang::Token& token : tokens) {
        const auto lc = sources.lineCol(id, token.offset);
        const std::string text(nlang::tokenText(sources.file(id), token));
        std::printf("%u:%u\t%-12s\t", lc.line, lc.column, nlang::tokenKindName(token.kind));
        for (char c : text) {
            if (c == '\n') {
                std::printf("\\n");
            } else if (c == '\r') {
                std::printf("\\r");
            } else if (c == '\t') {
                std::printf("\\t");
            } else {
                std::fputc(c, stdout);
            }
        }
        std::fputc('\n', stdout);
    }

    diagnostics.printAll(stderr, sources, cli.color);
    return diagnostics.hasErrors() ? 1 : 0;
}

bool takeValue(int& i, int argc, char** argv, const char* name, std::string& out, nlang::ColorMode color) {
    if (i + 1 >= argc) {
        printDriverDiagnostic(color, 4, 1, std::string(name) + " requires a value");
        return false;
    }
    out = argv[++i];
    return true;
}

} // namespace

int main(int argc, char** argv) {
    CliOptions cli;
    if (argc <= 1) {
        printHelp(cli.color);
        return 0;
    }

    for (int i = 1; i < argc; ++i) {
        const char* arg = argv[i];

        if (isOption(arg, "--no-color")) {
            cli.color = nlang::ColorMode::Never;
            continue;
        }
        if (startsWith(arg, "--color=")) {
            const std::string_view mode = arg + 8;
            if (mode == "auto") {
                cli.color = nlang::ColorMode::Auto;
            } else if (mode == "always") {
                cli.color = nlang::ColorMode::Always;
            } else if (mode == "never") {
                cli.color = nlang::ColorMode::Never;
            } else {
                printDriverDiagnostic(cli.color, 4, 5, "--color requires auto, always or never");
                return 2;
            }
            continue;
        }
        if (isOption(arg, "--version")) {
            std::printf("nlang %s\n", nlang::kVersion);
            return 0;
        }
        if (isOption(arg, "--help") || isOption(arg, "-h")) {
            printHelp(cli.color);
            return 0;
        }
        if (isOption(arg, "--llvm-selftest")) {
            const char* dir = (i + 1 < argc && argv[i + 1][0] != '-') ? argv[++i] : nullptr;
            return nlang::runLlvmSelftest(dir);
        }

        if (arg[0] == '-') {
            if (isOption(arg, "-o")) {
                if (!takeValue(i, argc, argv, "-o", cli.output, cli.color)) {
                    return 2;
                }
                continue;
            }
            if (isOption(arg, "-p") || isOption(arg, "--plugin")) {
                std::string value;
                if (!takeValue(i, argc, argv, arg, value, cli.color)) {
                    return 2;
                }
                cli.pluginNames.push_back(std::move(value));
                continue;
            }
            if (isOption(arg, "-P") || isOption(arg, "--plugin-dir")) {
                std::string value;
                if (!takeValue(i, argc, argv, arg, value, cli.color)) {
                    return 2;
                }
                cli.pluginDirs.push_back(std::move(value));
                continue;
            }
            if (isOption(arg, "-L") || isOption(arg, "--link-dir")) {
                std::string v;
                if (!takeValue(i, argc, argv, arg, v, cli.color)) {
                    return 2;
                }
                cli.linkDirs.push_back(v);
                continue;
            }
            if (startsWith(arg, "-L") && arg[2] != '\0') {
                cli.linkDirs.push_back(std::string(arg + 2));
                continue;
            }
            if (isOption(arg, "-l") || isOption(arg, "--link-lib")) {
                std::string v;
                if (!takeValue(i, argc, argv, arg, v, cli.color)) {
                    return 2;
                }
                cli.linkLibs.push_back(v);
                continue;
            }
            if (startsWith(arg, "-l") && arg[2] != '\0') {
                cli.linkLibs.push_back(std::string(arg + 2));
                continue;
            }
            if (isOption(arg, "-I") || isOption(arg, "--include-dir")) {
                std::string v;
                if (!takeValue(i, argc, argv, arg, v, cli.color)) {
                    return 2;
                }
                cli.includeDirs.push_back(v);
                continue;
            }
            if (startsWith(arg, "-I") && arg[2] != '\0') {
                cli.includeDirs.push_back(std::string(arg + 2));
                continue;
            }
            if (isOption(arg, "--stdlib-dir")) {
                if (!takeValue(i, argc, argv, "--stdlib-dir", cli.stdlibDir, cli.color)) {
                    return 2;
                }
                continue;
            }
            if (isOption(arg, "--cc")) {
                if (!takeValue(i, argc, argv, "--cc", cli.cc, cli.color)) {
                    return 2;
                }
                continue;
            }
            if (isOption(arg, "--target")) {
                if (!takeValue(i, argc, argv, "--target", cli.target, cli.color)) {
                    return 2;
                }
                cli.target = nlang::normalizeTargetTriple(cli.target);
                continue;
            }
            if (isOption(arg, "--link-arg")) {
                std::string v;
                if (!takeValue(i, argc, argv, "--link-arg", v, cli.color)) {
                    return 2;
                }
                cli.linkArgs.push_back(v);
                continue;
            }
            if (startsWith(arg, "-Wl,")) {
                cli.linkArgs.push_back(std::string(arg));
                continue;
            }
            if (startsWith(arg, "-D") && arg[2] != '\0') {
                cli.defines.push_back(std::string(arg + 2));
                continue;
            }
            if (isOption(arg, "-D")) {
                std::string v;
                if (!takeValue(i, argc, argv, "-D", v, cli.color)) {
                    return 2;
                }
                cli.defines.push_back(v);
                continue;
            }
            if (std::strncmp(arg, "-O", 2) == 0) {
                if (arg[2] == '\0') {
                    cli.optLevel = 2;
                } else if (arg[2] >= '0' && arg[2] <= '4' && arg[3] == '\0') {
                    cli.optLevel = arg[2] - '0';
                } else {
                    printDriverDiagnostic(cli.color, 4, 6, "optimization level must be between 0 and 4");
                    return 2;
                }
                continue;
            }
            if (isOption(arg, "-g")) {
                cli.debugInfo = true;
                continue;
            }
            if (isOption(arg, "-v") || isOption(arg, "--verbose")) {
                cli.verbose = true;
                continue;
            }
            if (isOption(arg, "--dump-tokens")) {
                cli.dumpTokens = true;
                continue;
            }
            if (isOption(arg, "--dump-ast")) {
                cli.dumpAst = true;
                continue;
            }
            if (isOption(arg, "--check")) {
                cli.check = true;
                continue;
            }
            if (isOption(arg, "--run")) {
                cli.run = true;
                continue;
            }
            if (isOption(arg, "--emit-llvm")) {
                cli.emitLLVM = true;
                continue;
            }
            if (isOption(arg, "--emit-obj") || isOption(arg, "-c")) {
                cli.emitObj = true;
                continue;
            }
            if (isOption(arg, "--postprocess")) {
                cli.postprocess = true;
                continue;
            }
            if (isOption(arg, "--no-postprocess")) {
                cli.postprocess = false;
                continue;
            }
            if (isOption(arg, "--acec")) {
                cli.acec = true;
                continue;
            }
            if (isOption(arg, "--no-acec")) {
                cli.acec = false;
                continue;
            }
            if (isOption(arg, "--forward-check")) {
                cli.forwardCheck = true;
                continue;
            }
            if (isOption(arg, "--no-forward-check")) {
                cli.forwardCheck = false;
                continue;
            }
            printDriverDiagnostic(cli.color, 4, 2, "unknown option '" + std::string(arg) + "'");
            return 2;
        }

        if (!cli.input.empty()) {
            printDriverDiagnostic(cli.color, 4, 3, "more than one input file");
            return 2;
        }
        cli.input = arg;
    }

    if (cli.input.empty()) {
        printDriverDiagnostic(cli.color, 4, 3, "no input file");
        return 2;
    }

    nlang::PluginRegistry plugins;
    nlang::Diagnostics pluginDiagnostics;
    const bool loaded = plugins.load(cli.pluginNames, cli.pluginDirs, pluginDiagnostics);
    pluginDiagnostics.printAll(stderr, nlang::SourceManager{}, cli.color);
    if (!loaded) {
        return 2;
    }

    if (cli.dumpTokens) {
        return dumpTokens(cli.input, cli, plugins);
    }
    if (cli.dumpAst) {
        return dumpAst(cli.input, cli, plugins);
    }
    if (cli.check) {
        return checkFile(cli.input, cli, plugins);
    }

    printBanner(cli.color);
    std::printf("\nInput File: %s\n", cli.input.c_str());
    std::printf("Output File: %s\n\n", cli.output.empty() ? "(default)" : cli.output.c_str());

    return compileFile(cli.input, cli, plugins);
}
