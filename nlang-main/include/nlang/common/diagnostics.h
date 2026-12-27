// --==:: N Language. ::==--
// Module: N -> Compiler -> Core -> Common -> Diagnostics

#pragma once

#include "nlang/common/source.h"

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace nlang {

enum class Stage : std::uint32_t {
    Lexer = 1,
    Parser = 2,
    Sema = 3,
    ForwardCheck = 4,
    Backend = 5,
    Driver = 6,
    ACEC = 7,
};

const char* stageName(Stage stage);

enum class Severity { Error, Warning, Note };
enum class ColorMode { Auto, Always, Never };
enum class TextStyle { Plain, Muted, Accent, Warning, Error, Note, Reset };

bool terminalColorEnabled(std::FILE* out, ColorMode mode);
const char* terminalStyle(TextStyle style, bool enabled);

struct Diagnostic {
    Stage stage = Stage::Driver;
    std::uint32_t section = 0;
    std::uint32_t code = 0;
    std::string message;
    SourceSpan span;
    Severity severity = Severity::Error;
};

void printDiagnostic(std::FILE* out, const Diagnostic& diag, ColorMode color);

class Diagnostics {
public:
    void error(Stage stage, std::uint32_t section, std::uint32_t code, std::string message, SourceSpan span = {});
    void warn(Stage stage, std::uint32_t section, std::uint32_t code, std::string message, SourceSpan span = {});
    void note(Stage stage, std::uint32_t section, std::uint32_t code, std::string message, SourceSpan span = {});

    bool hasErrors() const {
        return errorCount_ > 0;
    }

    std::size_t errorCount() const {
        return errorCount_;
    }

    std::size_t warningCount() const {
        return warningCount_;
    }

    const std::vector<Diagnostic>& all() const {
        return diagnostics_;
    }

    void printAll(std::FILE* out, const SourceManager& sources, ColorMode color = ColorMode::Auto) const;

private:
    std::vector<Diagnostic> diagnostics_;
    std::size_t errorCount_ = 0;
    std::size_t warningCount_ = 0;
};

// Renders the severity and the stable stage:section:code identifier.
std::string formatErrorId(const Diagnostic& diag);

} // namespace nlang
