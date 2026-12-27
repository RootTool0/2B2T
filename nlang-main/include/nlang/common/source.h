// --==:: N Language. ::==--
// Module: N -> Compiler -> Core -> Common -> Source

#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace nlang {

using SourceId = std::uint32_t;
inline constexpr SourceId kInvalidSourceId = static_cast<SourceId>(-1);

struct LineCol {
    std::uint32_t line = 1;
    std::uint32_t column = 1;
};

struct SourceSpan {
    SourceId source = kInvalidSourceId;
    std::uint32_t offset = 0;
    std::uint32_t length = 0;

    bool valid() const {
        return source != kInvalidSourceId;
    }
};

struct SourceFile {
    std::string path;
    std::string content;
    std::vector<std::uint32_t> lineStarts;

    std::string_view text() const {
        return content;
    }
};

class SourceManager {
public:
    SourceId addFile(std::string path, std::string content);

    // On failure, return nullopt and set `error`.
    std::optional<SourceId> loadFile(const std::string& path, std::string& error);

    std::optional<SourceId> loadPath(const std::filesystem::path& path, std::string& error);

    const SourceFile& file(SourceId id) const;

    bool has(SourceId id) const {
        return id < files_.size();
    }

    LineCol lineCol(SourceId id, std::uint32_t offset) const;

    // 1-based line number; line 0 and lines past the end return an empty view.
    std::string_view lineText(SourceId id, std::uint32_t line) const;

    std::size_t size() const {
        return files_.size();
    }

private:
    std::vector<SourceFile> files_;
    std::size_t bytes_ = 0;
};

} // namespace nlang
