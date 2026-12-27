// --==:: N Language. ::==--
// Module: N -> Compiler -> Core -> Common -> Source

#include "nlang/common/source.h"

#include <algorithm>
#include <fstream>


namespace nlang {
namespace {

constexpr std::size_t maxFileBytes = 16 * 1024 * 1024;
constexpr std::size_t maxTotalBytes = 64 * 1024 * 1024;

std::vector<std::uint32_t> computeLineStarts(std::string_view text) {
    std::vector<std::uint32_t> starts;
    starts.push_back(0);
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '\n') {
            starts.push_back(static_cast<std::uint32_t>(i + 1));
        }
    }
    return starts;
}

bool isUtf8Continuation(unsigned char c) {
    return (c & 0xC0) == 0x80;
}

} // namespace

SourceId SourceManager::addFile(std::string path, std::string content) {
    if (content.size() > maxFileBytes || content.size() > maxTotalBytes - bytes_) {
        return kInvalidSourceId;
    }
    bytes_ += content.size();
    // Strip a UTF-8 BOM if present.
    if (content.size() >= 3 && static_cast<unsigned char>(content[0]) == 0xEF &&
        static_cast<unsigned char>(content[1]) == 0xBB && static_cast<unsigned char>(content[2]) == 0xBF) {
        content.erase(0, 3);
    }

    SourceFile file;
    file.path = std::move(path);
    file.content = std::move(content);
    file.lineStarts = computeLineStarts(file.content);

    files_.push_back(std::move(file));
    return static_cast<SourceId>(files_.size() - 1);
}

std::optional<SourceId> SourceManager::loadFile(const std::string& path, std::string& error) {
    return loadPath(std::filesystem::path(path), error);
}

std::optional<SourceId> SourceManager::loadPath(const std::filesystem::path& path, std::string& error) {
    const auto utf8 = path.u8string();
    const std::string name(utf8.begin(), utf8.end());
    std::error_code ec;
    if (!std::filesystem::is_regular_file(path, ec)) {
        error = "cannot open '" + name + "'";
        return std::nullopt;
    }
    const auto length = std::filesystem::file_size(path, ec);
    if (ec || length > maxFileBytes || length > maxTotalBytes - bytes_) {
        error = ec ? ec.message() : "source exceeds 16 MiB per file or 64 MiB per compilation";
        return std::nullopt;
    }
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        error = "cannot open '" + name + "'";
        return std::nullopt;
    }
    std::string content(static_cast<std::size_t>(length), '\0');
    if (!in.read(content.data(), static_cast<std::streamsize>(length)) || in.peek() != EOF || in.bad()) {
        error = "cannot read '" + name + "' or its size changed during compilation";
        return std::nullopt;
    }
    return addFile(name, std::move(content));
}

const SourceFile& SourceManager::file(SourceId id) const {
    return files_.at(id);
}

LineCol SourceManager::lineCol(SourceId id, std::uint32_t offset) const {
    const SourceFile& f = file(id);
    offset = std::min<std::uint32_t>(offset, static_cast<std::uint32_t>(f.content.size()));

    std::size_t lo = 0;
    std::size_t hi = f.lineStarts.size();
    while (lo + 1 < hi) {
        const std::size_t mid = (lo + hi) / 2;
        if (f.lineStarts[mid] <= offset) {
            lo = mid;
        } else {
            hi = mid;
        }
    }

    LineCol result;
    result.line = static_cast<std::uint32_t>(lo + 1);

    std::uint32_t column = 1;
    for (std::uint32_t i = f.lineStarts[lo]; i < offset; ++i) {
        if (!isUtf8Continuation(static_cast<unsigned char>(f.content[i]))) {
            ++column;
        }
    }
    result.column = column;
    return result;
}

std::string_view SourceManager::lineText(SourceId id, std::uint32_t line) const {
    const SourceFile& f = file(id);
    if (line == 0 || line > f.lineStarts.size()) {
        return {};
    }

    const std::uint32_t begin = f.lineStarts[line - 1];
    const std::uint32_t end =
        line < f.lineStarts.size() ? f.lineStarts[line] : static_cast<std::uint32_t>(f.content.size());

    std::string_view view(f.content.data() + begin, end - begin);
    while (!view.empty() && (view.back() == '\n' || view.back() == '\r')) {
        view.remove_suffix(1);
    }
    return view;
}

} // namespace nlang
