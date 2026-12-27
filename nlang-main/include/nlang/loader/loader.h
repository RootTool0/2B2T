// --==:: N Language. ::==--
// Module: N -> Compiler -> Core -> Loader

#pragma once

#include "nlang/ast/ast.h"
#include "nlang/common/diagnostics.h"
#include "nlang/common/source.h"

#include <filesystem>
#include <string>
#include <vector>

namespace nlang {

class PluginRegistry;

struct LoaderOptions {
    // Additional search paths for @add, after the including directory.
    std::vector<std::filesystem::path> searchDirs;

    // Load the .n files directly under each directory before the user module.
    std::vector<std::filesystem::path> preloadDirs;
#ifdef _WIN32
    std::string targetPlatform = "windows";
#else
    std::string targetPlatform = "linux";
#endif
    const PluginRegistry* plugins = nullptr;
};

// On Windows, narrow path constructors use the system code page.
std::filesystem::path utf8Path(const std::string& text);

// Flatten @add exports while preserving the linker names of native imports.
bool loadIncludes(Module& module, const std::filesystem::path& sourceDir, SourceManager& sources,
                  Diagnostics& diagnostics, const LoaderOptions& options);

} // namespace nlang
