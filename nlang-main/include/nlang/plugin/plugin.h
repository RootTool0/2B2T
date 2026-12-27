// --==:: N Language. ::==--
// Module: N -> Compiler -> Core -> Plugins

#pragma once

#include "nlang/common/source.h"

#include <memory>
#include <string>
#include <vector>

namespace nlang {

class Diagnostics;

class PluginRegistry {
public:
    PluginRegistry();
    ~PluginRegistry();
    PluginRegistry(const PluginRegistry&) = delete;
    PluginRegistry& operator=(const PluginRegistry&) = delete;

    bool load(const std::vector<std::string>& names, const std::vector<std::string>& paths, Diagnostics& diagnostics);

    // Expansions are added as virtual sources with the original file path.
    SourceId expand(SourceManager& sources, SourceId source, Diagnostics& diagnostics) const;

private:
    struct State;
    std::unique_ptr<State> state_;
};

} // namespace nlang
